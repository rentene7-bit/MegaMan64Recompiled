#ifndef REMASTER_XA_VOICE_HPP
#define REMASTER_XA_VOICE_HPP

#include <cstdint>
#include <string>
#include <vector>

/* XA line lookup from the voice disc's own executable. No table bytes are
 * stored in this repository. Cd_xa_play_id packs the id as: bits 0-15 track,
 * 16-27 file, 28-29 group, bit 30 loop (MegaManLegendsDecomp include/cd.h).
 * The US ROCK_NEO.EXE places Cd_xa_track_tbl at 0x80088EF8, Cd_xa_file_tbl at
 * 0x80088F9C and Cd_file_tbl at 0x80082CD0. Other discs are found by
 * SYSTEM.CNF and any *.EXE, then checked against those addresses. */

namespace remaster {

struct DiscFileInfo {
    std::string name;
    uint32_t lba = 0;
    uint32_t bytes = 0;
};

struct XaLine {
    uint32_t id = 0;
    uint32_t start_lba = 0;
    uint32_t end_lba = 0;
    uint8_t channel = 0;
    int rate_hz = 18900;
    bool stereo = false;
    /* Bit 30 of the packed id. Playback stores it and does not repeat the span. */
    bool loop = false;
};

struct XaIdParts {
    int group = 0;
    int file = 0;
    int track = 0;
    bool loop = false;
};

struct XaCatalog {
    bool ok = false;
    struct File {
        uint32_t lba = 0;
        int rate_hz = 18900;
        bool stereo = false;
        struct Track {
            uint8_t channel = 0;
            uint32_t start_off = 0;
            uint32_t end_off = 0;
        };
        std::vector<Track> tracks;
    };
    std::vector<File> groups[4];
};

/* big_endian selects a byte-swapped layout. Dialogue playback passes
 * kDialogueVoiceIdBigEndian: the opcode assembles the word little-endian. */
constexpr bool kDialogueVoiceIdBigEndian = false;
/* Moji opcode whose handler reads the voice id. One slot in 0x800B07BC. */
constexpr uint8_t kDialogueVoiceOpcode = 0x8F;
uint32_t xa_id_from_bytes(const uint8_t bytes[4], bool big_endian);
XaIdParts xa_unpack_id(uint32_t id);
std::string xa_stem(const std::string& filename);
/* Language letter before .XA when a digit precedes it (E, J, F, G, I, P, S), else 0. */
char xa_language_letter(const std::string& filename);
char xa_language_for_disc(const std::string& language);
/* Sample rate and stereo from an XA sector coding byte. False when the sector is not audio. */
bool xa_rate_from_sector(const uint8_t raw2352[2352], int& rate_hz, bool& stereo);
/* strtoul base 0. Hex (0x10) is accepted. False on empty or junk input. */
bool xa_parse_id(const char* text, uint32_t& id);
/* True when the text pointer is in RDRAM and the byte it points at is an opcode (>= 0x84). */
bool xa_dialogue_pointer_ok(uint32_t pointer, uint8_t opcode);

/* language is the voice disc's letter, or 0 to keep the file at the table LBA.
 * Returns how many tracks matched an .XA file and fit in that file. 0 rejects
 * the catalog: a file index with a real track and no .XA match is not used. */
int xa_catalog_from_exe(const uint8_t* exe, size_t size, const std::vector<DiscFileInfo>& files, char language, XaCatalog& out);
bool xa_resolve(const XaCatalog& catalog, uint32_t id, XaLine& line);

} // namespace remaster

#endif
