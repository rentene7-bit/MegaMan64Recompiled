#include "xa_voice.hpp"

#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>

namespace remaster {
namespace {

constexpr uint32_t kTrackTbl = 0x80088EF8u;
constexpr uint32_t kFileTbl = 0x80088F9Cu;
constexpr uint32_t kFiles = 0x80082CD0u;
constexpr int kFileCount = 248;
constexpr uint32_t kLoop = 0x40000000u;

uint32_t read_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
        (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

int32_t read_s32(const uint8_t* p) {
    return static_cast<int32_t>(read_u32(p));
}

bool ram_off(uint32_t t_addr, uint32_t t_size, size_t exe_size, uint32_t ram, size_t& off, size_t bytes) {
    if (ram < t_addr) {
        return false;
    }
    const uint32_t delta = ram - t_addr;
    if (delta >= t_size || bytes > t_size - delta) {
        return false;
    }
    off = static_cast<size_t>(0x800u) + delta;
    return off + bytes <= exe_size;
}

std::string upper_name(std::string name) {
    const auto semi = name.find(';');
    if (semi != std::string::npos) {
        name = name.substr(0, semi);
    }
    for (char& ch : name) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return name;
}

bool is_xa_name(const std::string& filename) {
    const std::string name = upper_name(filename);
    return name.size() >= 3 && name.compare(name.size() - 3, 3, ".XA") == 0;
}

const DiscFileInfo* find_lba(const std::vector<DiscFileInfo>& files, uint32_t lba) {
    for (const DiscFileInfo& info : files) {
        if (info.lba == lba) {
            return &info;
        }
    }
    return nullptr;
}

} // namespace

char xa_language_letter(const std::string& filename) {
    const std::string stem = xa_stem(filename);
    const std::string name = upper_name(filename);
    const auto dot = name.find('.');
    const std::string full = dot == std::string::npos ? name : name.substr(0, dot);
    if (full.size() < 2 || full.size() != stem.size() + 1) {
        return 0;
    }
    const char lang = full.back();
    if (lang == 'E' || lang == 'J' || lang == 'F' || lang == 'G' || lang == 'I' || lang == 'P' || lang == 'S') {
        return lang;
    }
    return 0;
}

uint32_t xa_id_from_bytes(const uint8_t bytes[4], bool big_endian) {
    if (bytes == nullptr) {
        return 0;
    }
    if (big_endian) {
        return (static_cast<uint32_t>(bytes[0]) << 24) | (static_cast<uint32_t>(bytes[1]) << 16) |
            (static_cast<uint32_t>(bytes[2]) << 8) | static_cast<uint32_t>(bytes[3]);
    }
    return static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8) |
        (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
}

XaIdParts xa_unpack_id(uint32_t id) {
    XaIdParts parts;
    parts.group = static_cast<int>((id >> 28) & 3u);
    /* ((id << 4) >> 20) keeps bits 16-27. Unsigned, so the shift is logical. */
    parts.file = static_cast<int>((id << 4) >> 20);
    parts.track = static_cast<int>(id & 0xFFFFu);
    parts.loop = (id & kLoop) != 0;
    return parts;
}

std::string xa_stem(const std::string& filename) {
    std::string name = upper_name(filename);
    const auto dot = name.find('.');
    std::string stem = dot == std::string::npos ? name : name.substr(0, dot);
    /* XA1806E and XA1806J are the same line file. The language letter is the
     * last character only when a digit sits in front of it. */
    if (stem.size() >= 2 && std::isdigit(static_cast<unsigned char>(stem[stem.size() - 2])) != 0) {
        const char lang = stem.back();
        if (lang == 'E' || lang == 'J' || lang == 'F' || lang == 'G' || lang == 'I' || lang == 'P' || lang == 'S') {
            stem.pop_back();
        }
    }
    return stem;
}

char xa_language_for_disc(const std::string& language) {
    if (language == "english") return 'E';
    if (language == "japanese") return 'J';
    if (language == "french") return 'F';
    if (language == "german") return 'G';
    if (language == "italian") return 'I';
    if (language == "spanish") return 'S';
    return 0;
}

bool xa_rate_from_sector(const uint8_t raw2352[2352], int& rate_hz, bool& stereo) {
    if (raw2352 == nullptr || (raw2352[18] & 0x04) == 0) {
        return false;
    }
    stereo = (raw2352[19] & 0x03) == 1;
    rate_hz = (raw2352[19] & 0x04) ? 18900 : 37800;
    return true;
}

bool xa_parse_id(const char* text, uint32_t& id) {
    if (text == nullptr) {
        return false;
    }
    while (*text == ' ' || *text == '\t' || *text == '"') {
        text++;
    }
    if (*text == '\0') {
        return false;
    }
    char* end = nullptr;
    errno = 0;
    const unsigned long value = std::strtoul(text, &end, 0);
    if (end == text || errno == ERANGE || value > 0xFFFFFFFFul) {
        return false;
    }
    while (*end == ' ' || *end == '\t' || *end == '"') {
        end++;
    }
    if (*end != '\0' && *end != ',' && *end != '}' && *end != ']' && *end != '\n' && *end != '\r') {
        return false;
    }
    id = static_cast<uint32_t>(value);
    return true;
}

bool xa_dialogue_pointer_ok(uint32_t pointer, uint8_t opcode) {
    if (pointer < 0x80000000u || pointer >= 0x80800000u) {
        return false;
    }
    return opcode >= 0x84;
}

int xa_catalog_from_exe(const uint8_t* exe, size_t size, const std::vector<DiscFileInfo>& files, char language, XaCatalog& out) {
    out = {};
    if (exe == nullptr || size < 0x800u + 32u || std::memcmp(exe, "PS-X EXE", 8) != 0) {
        return false;
    }
    const uint32_t t_addr = read_u32(exe + 0x18);
    const uint32_t t_size = read_u32(exe + 0x1C);
    size_t track_off = 0;
    size_t file_off = 0;
    size_t files_off = 0;
    if (!ram_off(t_addr, t_size, size, kTrackTbl, track_off, 16u * 4u) ||
        !ram_off(t_addr, t_size, size, kFileTbl, file_off, 16u * 4u) ||
        !ram_off(t_addr, t_size, size, kFiles, files_off, static_cast<size_t>(kFileCount) * 12u)) {
        return false;
    }
    auto ptr_at = [&](size_t off) { return read_u32(exe + off); };
    auto in_ram = [&](uint32_t ram, size_t bytes) {
        size_t ignored = 0;
        return ram_off(t_addr, t_size, size, ram, ignored, bytes);
    };

    int stored = 0;
    bool reject = false;
    for (int group = 0; group < 4 && !reject; ++group) {
        const uint32_t file_row = ptr_at(file_off + static_cast<size_t>(group) * 4u);
        const uint32_t track_row = ptr_at(track_off + static_cast<size_t>(group) * 4u);
        if (file_row == 0 || track_row == 0 || !in_ram(file_row, 4) || !in_ram(track_row, 4)) {
            continue;
        }
        size_t file_row_off = 0;
        size_t track_row_off = 0;
        if (!ram_off(t_addr, t_size, size, file_row, file_row_off, 4) ||
            !ram_off(t_addr, t_size, size, track_row, track_row_off, 4)) {
            continue;
        }
        int file_count = 32;
        if (group + 1 < 16) {
            const uint32_t next = ptr_at(file_off + static_cast<size_t>(group + 1) * 4u);
            if (next > file_row && ((next - file_row) % 4u) == 0) {
                const uint32_t count = (next - file_row) / 4u;
                if (count > 0 && count <= 256u) {
                    file_count = static_cast<int>(count);
                }
            }
        }
        out.groups[group].resize(static_cast<size_t>(file_count));
        for (int file = 0; file < file_count; ++file) {
            size_t index_off = 0;
            if (!ram_off(t_addr, t_size, size, file_row + static_cast<uint32_t>(file * 4), index_off, 4)) {
                break;
            }
            const int32_t file_index = read_s32(exe + index_off);
            if (file_index < 0 || file_index >= kFileCount) {
                continue;
            }
            size_t entry_off = 0;
            if (!ram_off(t_addr, t_size, size, kFiles + static_cast<uint32_t>(file_index) * 12u, entry_off, 8)) {
                continue;
            }
            const int32_t sector = read_s32(exe + entry_off);
            if (sector < 0) {
                continue;
            }
            const DiscFileInfo* exact = find_lba(files, static_cast<uint32_t>(sector));
            const bool exact_xa = exact != nullptr && is_xa_name(exact->name);
            const DiscFileInfo* chosen = exact_xa ? exact : nullptr;
            if (exact_xa && language != 0 && xa_language_letter(exact->name) != language) {
                const std::string stem = xa_stem(exact->name);
                for (const DiscFileInfo& info : files) {
                    if (!is_xa_name(info.name) || xa_stem(info.name) != stem) {
                        continue;
                    }
                    if (xa_language_letter(info.name) == language) {
                        chosen = &info;
                        break;
                    }
                }
            }
            size_t track_ptr_off = 0;
            if (!ram_off(t_addr, t_size, size, track_row + static_cast<uint32_t>(file * 4), track_ptr_off, 4)) {
                continue;
            }
            const uint32_t tracks = ptr_at(track_ptr_off);
            if (tracks == 0) {
                continue;
            }
            int track_count = 64;
            const uint32_t next_file = file + 1 < file_count ? track_row + static_cast<uint32_t>((file + 1) * 4) : 0;
            if (next_file != 0) {
                size_t next_off = 0;
                if (ram_off(t_addr, t_size, size, next_file, next_off, 4)) {
                    const uint32_t next_tracks = ptr_at(next_off);
                    if (next_tracks > tracks && ((next_tracks - tracks) % 8u) == 0) {
                        const uint32_t count = (next_tracks - tracks) / 8u;
                        if (count > 0 && count <= 4096u) {
                            track_count = static_cast<int>(count);
                        }
                    }
                }
            }
            bool used = false;
            for (int track = 0; track < track_count; ++track) {
                size_t rec_off = 0;
                if (!ram_off(t_addr, t_size, size, tracks + static_cast<uint32_t>(track * 8), rec_off, 8)) {
                    break;
                }
                const uint32_t start = read_u32(exe + rec_off) & 0x00FFFFFFu;
                const uint32_t end = read_u32(exe + rec_off + 4) & 0x00FFFFFFu;
                if (end > start) {
                    used = true;
                    break;
                }
            }
            if (!used) {
                continue;
            }
            /* A track that points at a missing file, or at something that is
             * not .XA, must not be stored as a raw sector. */
            if (chosen == nullptr) {
                reject = true;
                break;
            }
            const uint32_t sectors = chosen->bytes == 0 ? 0u : static_cast<uint32_t>((chosen->bytes + 2047u) / 2048u);
            XaCatalog::File& slot = out.groups[group][static_cast<size_t>(file)];
            slot.lba = chosen->lba;
            slot.rate_hz = 37800;
            slot.stereo = false;
            slot.tracks.resize(static_cast<size_t>(track_count));
            for (int track = 0; track < track_count; ++track) {
                size_t rec_off = 0;
                if (!ram_off(t_addr, t_size, size, tracks + static_cast<uint32_t>(track * 8), rec_off, 8)) {
                    break;
                }
                const uint32_t start = read_u32(exe + rec_off);
                const uint32_t end = read_u32(exe + rec_off + 4);
                XaCatalog::File::Track rec;
                rec.channel = static_cast<uint8_t>(start >> 24);
                rec.start_off = start & 0x00FFFFFFu;
                rec.end_off = end & 0x00FFFFFFu;
                if (rec.start_off >= sectors) {
                    continue;
                }
                if (rec.end_off > sectors) {
                    rec.end_off = sectors;
                }
                if (rec.end_off <= rec.start_off) {
                    continue;
                }
                slot.tracks[static_cast<size_t>(track)] = rec;
                stored++;
            }
        }
    }
    if (reject || stored == 0) {
        out = {};
        return 0;
    }
    out.ok = true;
    return stored;
}

bool xa_resolve(const XaCatalog& catalog, uint32_t id, XaLine& line) {
    if (!catalog.ok) {
        return false;
    }
    const XaIdParts parts = xa_unpack_id(id);
    if (parts.group < 0 || parts.group >= 4) {
        return false;
    }
    const auto& files = catalog.groups[parts.group];
    if (parts.file < 0 || parts.file >= static_cast<int>(files.size())) {
        return false;
    }
    const auto& file = files[static_cast<size_t>(parts.file)];
    if (parts.track < 0 || parts.track >= static_cast<int>(file.tracks.size())) {
        return false;
    }
    const auto& track = file.tracks[static_cast<size_t>(parts.track)];
    line.id = id;
    line.start_lba = file.lba + track.start_off;
    line.end_lba = file.lba + track.end_off;
    line.channel = track.channel;
    line.rate_hz = file.rate_hz;
    line.stereo = file.stereo;
    line.loop = parts.loop;
    return line.end_lba > line.start_lba;
}

} // namespace remaster
