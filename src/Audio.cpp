#include "Audio.h"

#include <miniaudio.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace isola::detail {

    namespace {

        // What a sound file holds, measured once when it is loaded
        struct Measured {
            float loudness = 0.0f;  // RMS of its loud parts
            float start = 0.0f;     // seconds of silence before the sound begins
        };

        // The files come from different people and are recorded at very different levels, some with a
        // second of silence in front. Measuring them lets each one be played at a level that was chosen
        // for its role, and from where it actually starts.
        Measured measure(const std::filesystem::path& file) {
            Measured m;
            ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 1, 0);
            ma_decoder decoder;
#ifdef _WIN32
            if (ma_decoder_init_file_w(file.wstring().c_str(), &config, &decoder) != MA_SUCCESS) {
                return m;
            }
#else
            if (ma_decoder_init_file(file.string().c_str(), &config, &decoder) != MA_SUCCESS) {
                return m;
            }
#endif
            const ma_uint32 rate = decoder.outputSampleRate;
            std::vector<float> samples, chunk(4096);
            for (;;) {
                ma_uint64 got = 0;
                ma_result result = ma_decoder_read_pcm_frames(&decoder, chunk.data(), chunk.size(), &got);
                samples.insert(samples.end(), chunk.begin(), chunk.begin() + (size_t)got);
                if (result != MA_SUCCESS || got == 0 || samples.size() > (size_t)rate * 120) {
                    break;
                }
            }
            ma_decoder_uninit(&decoder);
            if (samples.empty() || rate == 0) {
                return m;
            }

            // Loudness: the 90th percentile of the RMS over 50 ms windows, so silence and tails don't count
            const size_t window = std::max<size_t>(1, rate / 20);
            std::vector<float> rms;
            float peak = 0.0f;
            for (size_t i = 0; i < samples.size(); i += window) {
                const size_t end = std::min(samples.size(), i + window);
                double sum = 0.0;
                for (size_t k = i; k < end; ++k) {
                    sum += (double)samples[k] * samples[k];
                    peak = std::max(peak, std::fabs(samples[k]));
                }
                rms.push_back((float)std::sqrt(sum / (double)(end - i)));
            }
            std::vector<float> sorted = rms;
            std::sort(sorted.begin(), sorted.end());
            m.loudness = sorted[(size_t)((sorted.size() - 1) * 0.9f)];

            // Where it starts: 30 ms before the first sample that reaches a twentieth of the peak
            for (size_t i = 0; i < samples.size(); ++i) {
                if (std::fabs(samples[i]) > peak * 0.05f) {
                    m.start = std::max(0.0f, (float)i / (float)rate - 0.03f);
                    break;
                }
            }
            if (m.start < 0.05f) {
                m.start = 0.0f;
            }
            return m;
        }

        struct Clip {
            ma_sound sound;
            bool loaded = false;
            float length = 0.0f;  // seconds
            float start = 0.0f;   // seconds to skip at the front
            float level = 1.0f;   // gain that brings it to the loudness asked for

            ~Clip() {
                if (loaded) {
                    ma_sound_uninit(&sound);
                }
            }
            void restart() {
                if (start > 0.0f) {
                    ma_sound_seek_to_second(&sound, start);
                } else {
                    ma_sound_seek_to_pcm_frame(&sound, 0);
                }
            }
        };

        // Variations of one sound, played one at a time
        struct Bank {
            std::vector<std::unique_ptr<Clip>> clips;
            int last = -1;
        };

        // A sound that never stops, made of clips that fade into each other. None of the recordings is
        // a clean loop, and a sequence of different waves or gusts sounds less mechanical than one loop.
        struct Layer {
            std::vector<std::unique_ptr<Clip>> clips;
            int current = -1;
            float overlap = 1.0f;  // seconds one clip fades into the next
            float gain = 0.0f, target = 0.0f;
            glm::vec3 direction{ 0.0f };  // from the listener; shorter than 1: less to one side
        };

    }  // namespace

    struct AudioSystem::Impl {
        ma_engine engine;
        ma_sound_group effects, ambience;
        bool engineUp = false, groupsUp = false;
        Bank steps[4];  // indexed by Surface
        Bank paddles, splashes;
        Layer wind, sea;
        glm::vec3 listener{ 0.0f };
        float time = 0.0f;
        int count = 0;
        std::mt19937 rng{ 0x150ca };

        ~Impl() {
            // Sounds first, then the groups they play through, then the engine
            for (Bank& b : steps) {
                b.clips.clear();
            }
            paddles.clips.clear();
            splashes.clips.clear();
            wind.clips.clear();
            sea.clips.clear();
            if (groupsUp) {
                ma_sound_group_uninit(&effects);
                ma_sound_group_uninit(&ambience);
            }
            if (engineUp) {
                ma_engine_uninit(&engine);
            }
        }

        float random(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); }

        // loudness: the level (RMS of its loud parts) this clip should play at when its gain is 1
        std::unique_ptr<Clip> load(const std::filesystem::path& file, ma_sound_group* group, bool spatial, float loudness) {
            std::error_code ec;
            if (!std::filesystem::exists(file, ec)) {
                return nullptr;
            }
            auto clip = std::make_unique<Clip>();
            const ma_uint32 flags = MA_SOUND_FLAG_DECODE | (spatial ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION);
#ifdef _WIN32
            ma_result result = ma_sound_init_from_file_w(&engine, file.wstring().c_str(), flags, group, nullptr, &clip->sound);
#else
            ma_result result = ma_sound_init_from_file(&engine, file.string().c_str(), flags, group, nullptr, &clip->sound);
#endif
            if (result != MA_SUCCESS) {
                std::cerr << "Audio: could not load " << file.string() << "\n";
                return nullptr;
            }
            clip->loaded = true;
            ma_sound_get_length_in_seconds(&clip->sound, &clip->length);
            const Measured m = measure(file);
            clip->start = m.start < clip->length * 0.6f ? m.start : 0.0f;
            clip->length -= clip->start;
            clip->level = m.loudness > 1e-4f ? glm::clamp(loudness / m.loudness, 0.1f, 8.0f) : 1.0f;
            if (spatial) {
                // Only the direction is used: how loud it is, is decided here, and nothing moves fast
                // enough to change pitch. No rolloff rather than ma_attenuation_model_none, which
                // turns the panning off as well.
                ma_sound_set_rolloff(&clip->sound, 0.0f);
                ma_sound_set_doppler_factor(&clip->sound, 0.0f);
            }
            ++count;
            return clip;
        }

        // name_1, name_2, ... with any of the formats the decoder reads
        void loadSet(std::vector<std::unique_ptr<Clip>>& out, const std::filesystem::path& dir, const std::string& name,
                     ma_sound_group* group, bool spatial, float loudness, int copies = 1) {
            for (int i = 1; i <= 16; ++i) {
                bool found = false;
                for (const char* ext : { ".flac", ".wav", ".ogg", ".mp3" }) {
                    const std::filesystem::path file = dir / (name + "_" + std::to_string(i) + ext);
                    for (int c = 0; c < copies; ++c) {
                        if (auto clip = load(file, group, spatial, loudness)) {
                            out.push_back(std::move(clip));
                            found = true;
                        }
                    }
                    if (found) {
                        break;
                    }
                }
                if (!found) {
                    break;
                }
            }
        }

        void play(Bank& bank, float volume, float pitchSpread) {
            const int n = (int)bank.clips.size();
            if (n == 0 || volume <= 0.001f) {
                return;
            }
            // Never the same variation twice in a row
            int i = n == 1 ? 0 : (bank.last + 1 + (int)(rng() % (unsigned)(n - 1))) % n;
            if (bank.last < 0) {
                i = (int)(rng() % (unsigned)n);
            }
            bank.last = i;
            Clip& clip = *bank.clips[i];
            clip.restart();
            ma_sound_set_volume(&clip.sound, volume * clip.level);
            ma_sound_set_pitch(&clip.sound, 1.0f + random(-pitchSpread, pitchSpread));
            ma_sound_start(&clip.sound);
        }

        void updateLayer(Layer& layer, float dt) {
            layer.gain += (layer.target - layer.gain) * std::min(1.0f, dt * 2.5f);
            if (layer.clips.empty()) {
                return;
            }
            // Ten metres out in its direction; straight overhead (equally in both ears) for none
            glm::vec3 offset = layer.direction;
            float side = glm::length(offset);
            offset = side > 1.0f ? offset / side : offset + glm::vec3(0.0f, std::sqrt(std::max(0.0f, 1.0f - side * side)), 0.0f);
            const glm::vec3 position = listener + offset * 10.0f;
            for (auto& clip : layer.clips) {
                ma_sound_set_volume(&clip->sound, layer.gain * clip->level);
                ma_sound_set_position(&clip->sound, position.x, position.y, position.z);
            }

            Clip* now = layer.current >= 0 ? layer.clips[layer.current].get() : nullptr;
            bool playing = now && ma_sound_is_playing(&now->sound);
            float remaining = 0.0f;
            if (playing) {
                float cursor = 0.0f;
                ma_sound_get_cursor_in_seconds(&now->sound, &cursor);
                remaining = now->start + now->length - cursor;
            }
            if (layer.gain < 0.003f && layer.target < 0.003f) {
                return;  // silent: let what plays run out
            }
            const float fade = now ? std::min(layer.overlap, now->length * 0.4f) : 0.0f;
            if (playing && remaining > fade) {
                return;
            }

            // Start the next clip under the tail of this one
            const int n = (int)layer.clips.size();
            int next = n == 1 ? 0 : (std::max(layer.current, 0) + 1 + (int)(rng() % (unsigned)(n - 1))) % n;
            Clip& clip = *layer.clips[next];
            if (playing && &clip != now) {
                ma_sound_set_fade_in_milliseconds(&now->sound, -1.0f, 0.0f, (ma_uint64)(std::max(remaining, 0.05f) * 1000.0f));
            }
            clip.restart();
            ma_sound_set_fade_in_milliseconds(&clip.sound, 0.0f, 1.0f, (ma_uint64)(std::min(layer.overlap, clip.length * 0.4f) * 1000.0f));
            ma_sound_start(&clip.sound);
            layer.current = next;
        }
    };

    AudioSystem::AudioSystem() = default;
    AudioSystem::~AudioSystem() = default;

    bool AudioSystem::active() const {
        return impl_ != nullptr;
    }
    int AudioSystem::soundCount() const {
        return impl_ ? impl_->count : 0;
    }

    bool AudioSystem::init(const std::filesystem::path& dir) {
        auto impl = std::make_unique<Impl>();
        if (ma_engine_init(nullptr, &impl->engine) != MA_SUCCESS) {
            std::cerr << "Audio: no sound device, running silent\n";
            return false;
        }
        impl->engineUp = true;
        if (ma_sound_group_init(&impl->engine, 0, nullptr, &impl->effects) != MA_SUCCESS) {
            return false;
        }
        if (ma_sound_group_init(&impl->engine, 0, nullptr, &impl->ambience) != MA_SUCCESS) {
            ma_sound_group_uninit(&impl->effects);
            return false;
        }
        impl->groupsUp = true;
        ma_engine_listener_set_world_up(&impl->engine, 0, 0.0f, 1.0f, 0.0f);

        // Levels chosen per role: a splash is louder than a step, and the ambience sits well under both
        ma_sound_group* fx = &impl->effects;
        impl->loadSet(impl->steps[(int)Surface::Grass].clips, dir / "footsteps", "grass", fx, false, 0.038f);
        impl->loadSet(impl->steps[(int)Surface::Sand].clips, dir / "footsteps", "sand", fx, false, 0.034f);
        impl->loadSet(impl->steps[(int)Surface::Stone].clips, dir / "footsteps", "stone", fx, false, 0.038f);
        impl->loadSet(impl->steps[(int)Surface::Water].clips, dir / "water", "paddle", fx, false, 0.055f);
        impl->loadSet(impl->paddles.clips, dir / "water", "paddle", fx, false, 0.088f);
        impl->loadSet(impl->paddles.clips, dir / "water", "splash", fx, false, 0.06f);
        impl->loadSet(impl->splashes.clips, dir / "water", "splash", fx, false, 0.22f);
        // Two copies of each ambience clip, so one can fade into itself when it is the only one
        impl->loadSet(impl->wind.clips, dir / "ambience", "wind", &impl->ambience, true, 0.023f, 2);
        impl->loadSet(impl->sea.clips, dir / "ambience", "wave", &impl->ambience, true, 0.05f, 2);
        impl->wind.overlap = 1.6f;
        impl->sea.overlap = 1.1f;
        if (impl->count == 0) {
            std::cerr << "Audio: no sounds found in " << dir.string() << ", running silent\n";
            return false;
        }
        impl_ = std::move(impl);
        return true;
    }

    void AudioSystem::setVolumes(float effects, float ambience) {
        if (!impl_) {
            return;
        }
        ma_sound_group_set_volume(&impl_->effects, glm::clamp(effects, 0.0f, 1.0f));
        ma_sound_group_set_volume(&impl_->ambience, glm::clamp(ambience, 0.0f, 1.0f));
    }

    void AudioSystem::setListener(const glm::vec3& position, const glm::vec3& forward) {
        if (!impl_) {
            return;
        }
        impl_->listener = position;
        ma_engine_listener_set_position(&impl_->engine, 0, position.x, position.y, position.z);
        ma_engine_listener_set_direction(&impl_->engine, 0, forward.x, forward.y, forward.z);
    }

    void AudioSystem::footstep(Surface surface, float loudness) {
        if (impl_) {
            impl_->play(impl_->steps[(int)surface], loudness * impl_->random(0.8f, 1.0f), 0.07f);
        }
    }

    void AudioSystem::paddle(float loudness) {
        if (impl_) {
            impl_->play(impl_->paddles, loudness * impl_->random(0.75f, 1.0f), 0.12f);
        }
    }

    void AudioSystem::splash(float loudness) {
        if (impl_) {
            impl_->play(impl_->splashes, loudness, 0.08f);
        }
    }

    void AudioSystem::setWind(const glm::vec3& from, float strength) {
        if (!impl_) {
            return;
        }
        // Half from its direction and half all around (the far ear gets about half of the near one):
        // wind in one ear only sounds like a fault
        impl_->wind.direction = from * 0.5f;
        impl_->wind.target = glm::clamp(strength, 0.0f, 1.5f);
    }

    void AudioSystem::setSea(const glm::vec3& towards, float nearness) {
        if (!impl_) {
            return;
        }
        impl_->sea.direction = towards * 0.75f;  // clearly to one side, never in one ear only
        impl_->sea.target = glm::clamp(nearness, 0.0f, 1.0f);
    }

    void AudioSystem::update(float dt) {
        if (!impl_) {
            return;
        }
        impl_->time += dt;
        // Gusts: the wind swells and drops over a few seconds, and swings a little around its heading
        const float t = impl_->time;
        const float gust = 0.62f + 0.24f * std::sin(t * 0.37f) + 0.14f * std::sin(t * 0.91f + 1.3f);
        const float swing = 0.30f * std::sin(t * 0.21f) + 0.12f * std::sin(t * 0.53f + 0.7f);
        const glm::vec3 d = impl_->wind.direction;
        const float c = std::cos(swing), s = std::sin(swing);
        const glm::vec3 heading = impl_->wind.direction;
        const float target = impl_->wind.target;
        impl_->wind.direction = glm::vec3(d.x * c - d.z * s, d.y, d.x * s + d.z * c);
        impl_->wind.target = target * gust;
        impl_->updateLayer(impl_->wind, dt);
        impl_->wind.direction = heading;
        impl_->wind.target = target;
        impl_->updateLayer(impl_->sea, dt);
    }

}  // namespace isola::detail
