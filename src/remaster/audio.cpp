#include "disc_internal.hpp"
#include "xa.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <vector>

namespace remaster {
namespace {

struct Playback {
    bool voice = false;
    bool music = false;
    int source = 0;
    int stream = -1;
    int track = -1;
    uint32_t sector = 0;
    uint32_t sector_count = 0;
    uint32_t start_lba = 0;
    uint8_t channel = 0;
    int rate_hz = 37800;
    bool stereo = true;
    bool table_span = false;
    bool loop = false;
    uint32_t line_id = 0;
    bool have_line = false;
    uint32_t sectors_read = 0;
    uint32_t last_lba = 0;
    xa::ChannelState xa_state[2];
    std::vector<int16_t> decoded;
    size_t decoded_pos = 0;
    double resample_pos = 0.0;
};

std::mutex playback_mutex;
Playback voice_pb;
Playback music_pb;
float output_gain = 1.0f;

void apply_coding_rate(int source, uint32_t start_lba, uint32_t end_lba, uint8_t channel, int& rate, bool& stereo) {
    uint8_t raw[2352];
    const uint32_t span = end_lba - start_lba;
    const uint32_t limit = span < 16u ? span : 16u;
    for (uint32_t i = 0; i < limit; i++) {
        if (!disc::read_raw_of(source, start_lba + i, raw)) {
            break;
        }
        if (raw[17] != channel) {
            continue;
        }
        int sector_rate = 0;
        bool sector_stereo = false;
        if (xa_rate_from_sector(raw, sector_rate, sector_stereo)) {
            rate = sector_rate;
            stereo = sector_stereo;
            return;
        }
    }
}

void reset_playback(Playback& play) {
    play = {};
}

constexpr int kMaxSectorsPerPull = 32;

bool pull_voice_frames(Playback& play, int16_t* dst, size_t frames) {
    size_t filled = 0;
    int sectors = 0;
    bool capped = false;
    while (filled < frames) {
        if (play.decoded_pos >= play.decoded.size()) {
            play.decoded.clear();
            play.decoded_pos = 0;
            if (play.sector >= play.sector_count) {
                break;
            }
            if (sectors >= kMaxSectorsPerPull) {
                capped = true;
                break;
            }
            uint8_t raw[2352];
            const bool got = disc::read_raw_of(play.source, play.start_lba + play.sector, raw);
            play.sector++;
            sectors++;
            if (!got) {
                break;
            }
            play.sectors_read++;
            play.last_lba = play.start_lba + play.sector - 1;
            /* Table lines end at the track offset, not at EOR. EOR on the US
             * disc does not mark a line, and it must not cancel another channel. */
            if (!play.table_span && (raw[18] & 0x01) != 0) {
                play.sector = play.sector_count;
                break;
            }
            if (raw[17] != play.channel || (raw[18] & 0x04) == 0) {
                continue;
            }
            play.decoded.resize(4096 * 2);
            int rate = play.rate_hz;
            bool stereo = play.stereo;
            const size_t produced = xa::decode_sector(raw, play.xa_state, play.decoded.data(), &rate, &stereo);
            play.decoded.resize(produced * 2);
            play.rate_hz = rate;
        }
        const size_t have = (play.decoded.size() - play.decoded_pos) / 2;
        const size_t take = std::min(have, frames - filled);
        std::copy_n(play.decoded.begin() + static_cast<std::ptrdiff_t>(play.decoded_pos), take * 2, dst + filled * 2);
        play.decoded_pos += take * 2;
        filled += take;
    }
    if (filled < frames) {
        std::fill(dst + filled * 2, dst + frames * 2, 0);
        if (!capped) {
            play.voice = false;
        }
    }
    return filled > 0;
}

bool pull_cdda_frames(Playback& play, int16_t* dst, size_t frames) {
    size_t filled = 0;
    while (filled < frames) {
        if (play.decoded_pos >= play.decoded.size()) {
            play.decoded.clear();
            play.decoded_pos = 0;
            if (play.sector >= play.sector_count) {
                break;
            }
            uint8_t raw[2352];
            const bool got = disc::read_cdda_of(play.source, play.track, play.sector, raw);
            play.sector++;
            if (!got) {
                break;
            }
            play.decoded.resize((2352 / 4) * 2);
            for (int i = 0; i < 2352 / 4; i++) {
                int16_t left = static_cast<int16_t>(raw[i * 4] | (raw[i * 4 + 1] << 8));
                int16_t right = static_cast<int16_t>(raw[i * 4 + 2] | (raw[i * 4 + 3] << 8));
                play.decoded[i * 2] = left;
                play.decoded[i * 2 + 1] = right;
            }
            play.rate_hz = 44100;
        }
        const size_t have = (play.decoded.size() - play.decoded_pos) / 2;
        const size_t take = std::min(have, frames - filled);
        std::copy_n(play.decoded.begin() + static_cast<std::ptrdiff_t>(play.decoded_pos), take * 2, dst + filled * 2);
        play.decoded_pos += take * 2;
        filled += take;
    }
    if (filled < frames) {
        std::fill(dst + filled * 2, dst + frames * 2, 0);
        play.music = false;
    }
    return filled > 0;
}

void mix_source(float* dst, size_t dst_frames, uint32_t dst_rate, const int16_t* src, size_t src_frames, int src_rate, float gain, double& cursor) {
    if (dst == nullptr || src == nullptr || dst_frames == 0 || src_frames == 0 || dst_rate == 0 || src_rate <= 0 || gain == 0.0f) {
        return;
    }
    const double step = static_cast<double>(src_rate) / static_cast<double>(dst_rate);
    for (size_t i = 0; i < dst_frames; i++) {
        if (cursor + 1.0 >= static_cast<double>(src_frames)) {
            break;
        }
        const size_t index = static_cast<size_t>(cursor);
        const double frac = cursor - static_cast<double>(index);
        for (int channel = 0; channel < 2; channel++) {
            const float a = src[index * 2 + channel] / 32768.0f;
            const float b = src[(index + 1) * 2 + channel] / 32768.0f;
            dst[i * 2 + channel] += (a + (b - a) * static_cast<float>(frac)) * gain;
        }
        cursor += step;
    }
}

void mix_playback(Playback& play, float* dst, size_t frames, uint32_t sample_rate) {
    if (!play.voice && !(play.music && ps1_music_enabled())) {
        return;
    }
    const int rate = play.rate_hz > 0 ? play.rate_hz : 37800;
    const double step = static_cast<double>(rate) / static_cast<double>(sample_rate);
    if (play.decoded_pos > 0 && play.decoded_pos < play.decoded.size()) {
        play.decoded.erase(play.decoded.begin(), play.decoded.begin() + static_cast<std::ptrdiff_t>(play.decoded_pos));
    } else if (play.decoded_pos >= play.decoded.size()) {
        play.decoded.clear();
    }
    play.decoded_pos = 0;
    const size_t have = play.decoded.size() / 2;
    const size_t need = static_cast<size_t>(std::ceil(static_cast<double>(frames) * step)) + 2;
    if (have < need) {
        const size_t missing = need - have;
        std::vector<int16_t> kept = play.decoded;
        play.decoded.clear();
        std::vector<int16_t> more(missing * 2);
        if (play.voice) {
            pull_voice_frames(play, more.data(), missing);
        } else if (play.music && ps1_music_enabled()) {
            pull_cdda_frames(play, more.data(), missing);
        }
        std::vector<int16_t> tail;
        if (play.decoded_pos < play.decoded.size()) {
            tail.assign(play.decoded.begin() + static_cast<std::ptrdiff_t>(play.decoded_pos), play.decoded.end());
        }
        play.decoded = std::move(kept);
        play.decoded.insert(play.decoded.end(), more.begin(), more.end());
        play.decoded.insert(play.decoded.end(), tail.begin(), tail.end());
        play.decoded_pos = 0;
    }
    if (play.decoded.size() < 4) {
        return;
    }
    const float gain = output_gain * (play.voice ? 0.9f : 0.55f);
    const size_t src_frames = play.decoded.size() / 2;
    mix_source(dst, frames, sample_rate, play.decoded.data(), src_frames, rate, gain, play.resample_pos);
    const size_t consumed = static_cast<size_t>(play.resample_pos);
    if (consumed > 0 && consumed < src_frames) {
        play.decoded.erase(play.decoded.begin(), play.decoded.begin() + static_cast<std::ptrdiff_t>(consumed * 2));
        play.resample_pos -= static_cast<double>(consumed);
    } else if (consumed >= src_frames) {
        play.decoded.clear();
        play.resample_pos = 0.0;
    }
}

} // namespace

void set_output_gain(float gain) {
    std::lock_guard lock(playback_mutex);
    output_gain = std::clamp(gain, 0.0f, 1.0f);
}

void stop_ps1_audio() {
    std::lock_guard lock(playback_mutex);
    reset_playback(voice_pb);
    reset_playback(music_pb);
}

bool begin_span(int source, uint32_t id, bool once, uint32_t start_lba, uint32_t end_lba, uint8_t channel, int rate, bool stereo, bool loop, bool table_span, int stream) {
    if (end_lba <= start_lba) {
        return false;
    }
    apply_coding_rate(source, start_lba, end_lba, channel, rate, stereo);
    std::lock_guard play_lock(playback_mutex);
    /* The dialogue hook must not rewind a line that already started. A later
     * box close clears this, and a different id still starts. */
    if (once && voice_pb.have_line && voice_pb.line_id == id) {
        return true;
    }
    /* Voice has its own playback. Resetting it must not stop CDDA. */
    reset_playback(voice_pb);
    voice_pb.voice = true;
    voice_pb.source = source;
    voice_pb.stream = stream;
    voice_pb.start_lba = start_lba;
    voice_pb.sector_count = end_lba - start_lba;
    voice_pb.channel = channel;
    voice_pb.rate_hz = rate > 0 ? rate : 18900;
    voice_pb.stereo = stereo;
    voice_pb.table_span = table_span;
    /* Bit 30 of the packed id is the loop flag. It is stored and ignored:
     * a line plays its span once and does not repeat. */
    voice_pb.loop = loop;
    voice_pb.line_id = id;
    voice_pb.have_line = once;
    return true;
}

bool play_voice(int id) {
    const int source = voice_disc_index();
    uint32_t start_lba = 0;
    uint32_t end_lba = 0;
    uint8_t channel = 0;
    int rate = 37800;
    bool stereo = true;
    int stream = -1;
    if (disc::lookup_override(source, static_cast<uint32_t>(id), start_lba, end_lba, channel, rate, stereo, stream)) {
        return begin_span(source, static_cast<uint32_t>(id), false, start_lba, end_lba, channel, rate, stereo, false, true, stream);
    }
    const auto streams = disc::copy_xa(source);
    int index = id;
    if (source == 0) {
        std::lock_guard disc_lock(disc::mutex());
        index = disc::voice_stream_index(id);
    }
    if (index < 0 || index >= static_cast<int>(streams.size())) {
        return false;
    }
    const disc::XaStream stream_info = streams[static_cast<size_t>(index)];
    return begin_span(source, static_cast<uint32_t>(id), false, stream_info.start_lba, stream_info.start_lba + stream_info.sector_count, stream_info.channel, stream_info.rate_hz, stream_info.stereo, false, false, index);
}

bool play_dialogue_id(uint32_t id) {
    const int source = voice_disc_index();
    uint32_t start_lba = 0;
    uint32_t end_lba = 0;
    uint8_t channel = 0;
    int rate = 18900;
    bool stereo = false;
    int stream = -1;
    if (disc::lookup_override(source, id, start_lba, end_lba, channel, rate, stereo, stream)) {
        return begin_span(source, id, true, start_lba, end_lba, channel, rate, stereo, false, true, stream);
    }
    XaLine line;
    if (!disc::lookup_line(source, id, line)) {
        return false;
    }
    return begin_span(source, id, true, line.start_lba, line.end_lba, line.channel, line.rate_hz, line.stereo, line.loop, true, -1);
}

void stop_voice() {
    std::lock_guard lock(playback_mutex);
    /* Only a dialogue line is stopped. play_voice and CDDA keep running.
     * Clearing the line id is unconditional for that dialogue state, including
     * when the span has already finished, so the same id can play again. */
    if (!voice_pb.have_line) {
        return;
    }
    reset_playback(voice_pb);
}

uint32_t voice_sectors_read() {
    std::lock_guard lock(playback_mutex);
    return voice_pb.sectors_read;
}

uint32_t voice_last_lba() {
    std::lock_guard lock(playback_mutex);
    return voice_pb.last_lba;
}

int voice_stream_playing() {
    std::lock_guard lock(playback_mutex);
    return voice_pb.stream;
}

int voice_rate_hz() {
    std::lock_guard lock(playback_mutex);
    return voice_pb.rate_hz;
}

bool voice_is_dialogue() {
    std::lock_guard lock(playback_mutex);
    return voice_pb.have_line;
}

bool music_active() {
    std::lock_guard lock(playback_mutex);
    return music_pb.music;
}

bool play_cdda_from(int disc_index, int track_index) {
    const auto tracks = disc::copy_cdda(disc_index);
    if (track_index < 0 || track_index >= static_cast<int>(tracks.size())) {
        return false;
    }
    std::lock_guard play_lock(playback_mutex);
    reset_playback(music_pb);
    music_pb.music = true;
    music_pb.source = disc_index;
    music_pb.track = track_index;
    music_pb.sector_count = tracks[static_cast<size_t>(track_index)].sector_count;
    music_pb.rate_hz = 44100;
    return true;
}

bool play_cdda_track(int track_index) {
    if (!ps1_music_enabled()) {
        return false;
    }
    return play_cdda_from(0, track_index);
}

bool voice_active() {
    std::lock_guard lock(playback_mutex);
    return voice_pb.voice;
}

void mix_audio(float* interleaved_stereo, size_t frames, uint32_t sample_rate) {
    if (interleaved_stereo == nullptr || frames == 0 || sample_rate == 0) {
        return;
    }
    std::lock_guard lock(playback_mutex);
    mix_playback(voice_pb, interleaved_stereo, frames, sample_rate);
    mix_playback(music_pb, interleaved_stereo, frames, sample_rate);
}

} // namespace remaster
