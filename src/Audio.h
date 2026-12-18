#pragma once

#include <glm/glm.hpp>

#include <filesystem>
#include <memory>

namespace isola::detail {

    // What the player is walking on
    enum class Surface { Grass, Sand, Stone, Water };

    // Everything the engine plays: footsteps, swimming, and the wind and sea around the player.
    // Sounds are loaded from <assets>/sounds (see its CREDITS.txt). Without a sound device, or with a
    // sound file missing, the calls below quietly do nothing.
    class AudioSystem {
    public:
        AudioSystem();
        ~AudioSystem();
        AudioSystem(const AudioSystem&) = delete;
        AudioSystem& operator=(const AudioSystem&) = delete;

        bool init(const std::filesystem::path& soundsDir);
        bool active() const;
        int soundCount() const;

        // Gains 0..1 for the two channels the engine plays on (master volume and mute included)
        void setVolumes(float effects, float ambience);
        void setListener(const glm::vec3& position, const glm::vec3& forward);

        // One-shots, heard at the listener. loudness: 1 is a normal walking step
        void footstep(Surface surface, float loudness);
        void paddle(float loudness);  // a swimming stroke
        void splash(float loudness);  // falling or jumping into water

        // Ambience. Both are heard from a direction, so they move between the ears as the player turns.
        // from: unit vector pointing to where the wind comes from. strength 0..1 (and a little over)
        void setWind(const glm::vec3& from, float strength);
        // towards: direction of the nearest shore, shorter than 1 when the water is all around.
        // nearness: 0 out of earshot .. 1 at the water's edge
        void setSea(const glm::vec3& towards, float nearness);

        // Once a frame: keeps the ambience playing and moves it with the listener
        void update(float dt);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

}  // namespace isola::detail
