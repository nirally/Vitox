// Vitox 0.2.0.74: launcher UI sounds - moving between tiles, opening Settings, starting a game.
#pragma once
#include <cstddef>
#include <cstdint>

namespace lsnd {
enum Sound : int { Move = 0, Settings = 1, Launch = 2 };
struct Clip {
    const int16_t *pcm; // 48 kHz stereo, interleaved
    size_t bytes;
};
extern const Clip k_clips[3]; // launcher_sound_data.cpp

// Plays a clip (starts the audio engine on first use; a failure only disables the sounds). A new Move replaces a Move
// that is still sounding, so holding a direction does not pile them up. Launch keeps playing after the launcher closes.
void play(Sound s);
} // namespace lsnd
