#ifndef REMASTER_AUDIO_PROBE_HPP
#define REMASTER_AUDIO_PROBE_HPP

#include <cstdint>

/* Playback counters for remaster_tests. Not part of the game API. */

namespace remaster {

uint32_t voice_sectors_read();
uint32_t voice_last_lba();
int voice_stream_playing();
int voice_rate_hz();
bool voice_is_dialogue();
bool music_active();

} // namespace remaster

#endif
