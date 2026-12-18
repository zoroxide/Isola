#pragma once

namespace isola {

    /// The player's volume choices (pause menu -> Settings -> Sound). The engine plays footsteps and
    /// swimming on the effects channel and wind and sea on the ambience channel (EngineConfig::audio).
    /// It has no music: read these through Engine::audio() for the game's own sounds.
    struct AudioSettings {
        float master = 1.0f;  ///< every volume is 0..1
        float music = 0.8f;
        float effects = 1.0f;
        float ambience = 0.8f;  ///< wind, sea, village life
        bool wind = false;      ///< play the wind (off by default: the sea is the only ambience)
        bool muted = false;

        /// Gain to play a channel at, e.g. gain(music): master x channel, or 0 while muted.
        float gain(float channel) const { return muted ? 0.0f : master * channel; }
    };

}  // namespace isola
