#include "addons.hpp"
#include "disc_internal.hpp"
#include "remaster.hpp"
#include "remaster_addons.hpp"
#include "remaster_flags.h"
#ifdef MM64R_RESEARCH
#include "research.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace remaster {
namespace {

std::filesystem::path g_app_folder;
SaveIdentityCache g_save_identity;
std::mutex g_identity_mu;
std::string g_autosave_signature;
std::optional<std::chrono::steady_clock::time_point> g_clock_override;
std::atomic<int> g_draw_distance{static_cast<int>(DrawDistance::Off)};
std::atomic<int> g_texture_budget{static_cast<int>(TextureBudget::Mb512)};
std::atomic<bool> g_ps1_music{false};
std::atomic<bool> g_cutscene_skip{false};
std::atomic<bool> g_skip_request{false};
std::atomic<bool> g_cutscene_active{false};
std::atomic<uint64_t> g_pack_generation{1};
std::chrono::steady_clock::time_point g_last_autosave{};

uint64_t directory_bytes(const std::filesystem::path& path, int depth, int& files_left) {
    if (depth > 4 || files_left <= 0) {
        return 0;
    }
    std::error_code ec;
    if (std::filesystem::is_regular_file(path, ec)) {
        files_left--;
        return std::filesystem::file_size(path, ec);
    }
    uint64_t total = 0;
    for (std::filesystem::directory_iterator it(path, ec), end; !ec && it != end && files_left > 0; it.increment(ec)) {
        total += directory_bytes(it->path(), depth + 1, files_left);
        if (total > (4ull << 30)) {
            break;
        }
    }
    return total;
}

bool is_save_name(const std::filesystem::path& path) {
    return save_filename(path.filename().string());
}

bool copy_file_limited(const std::filesystem::path& from, const std::filesystem::path& to, uint64_t& budget) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(from, ec);
    if (ec || size > budget || size > (8ull << 20)) {
        return false;
    }
    std::filesystem::create_directories(to.parent_path(), ec);
    std::ifstream in(from, std::ios::binary);
    std::ofstream out(to, std::ios::binary | std::ios::trunc);
    if (!in || !out) {
        return false;
    }
    char buffer[16 * 1024];
    uint64_t copied = 0;
    while (in && copied < size) {
        in.read(buffer, sizeof(buffer));
        const auto got = in.gcount();
        if (got > 0) {
            out.write(buffer, got);
            copied += static_cast<uint64_t>(got);
        }
    }
    if (!out) {
        return false;
    }
    budget -= copied;
    return true;
}

} // namespace

void set_app_folder(const std::filesystem::path& folder) {
    g_app_folder = folder;
    addons::bind_save_folder(folder);
}

std::filesystem::path app_folder() {
    return g_app_folder;
}

std::chrono::steady_clock::time_point clock_now() {
    if (g_clock_override.has_value()) {
        return *g_clock_override;
    }
    return std::chrono::steady_clock::now();
}

void set_clock_override(std::chrono::steady_clock::time_point now) {
    g_clock_override = now;
}

void clear_clock_override() {
    g_clock_override.reset();
}

bool save_filename(const std::string& filename) {
    const auto dot = filename.rfind('.');
    if (dot == std::string::npos) {
        return false;
    }
    std::string ext = filename.substr(dot);
    for (char& ch : ext) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return ext == ".bin";
}

std::string save_identity_key(const std::vector<std::string>& names) {
    std::vector<std::string> sorted = names;
    std::sort(sorted.begin(), sorted.end());
    std::string key;
    for (const std::string& name : sorted) {
        key.append(name);
        key.push_back('|');
    }
    return key;
}

std::string cached_save_identity(SaveIdentityCache& cache, std::chrono::steady_clock::time_point now, const std::vector<std::string>& names) {
    if (cache.ready && now - cache.at < std::chrono::seconds(3)) {
        return cache.key;
    }
    cache.key = save_identity_key(names);
    cache.at = now;
    cache.ready = true;
    return cache.key;
}

std::string save_file_identity() {
    std::lock_guard<std::mutex> lock(g_identity_mu);
    const auto now = clock_now();
    if (g_save_identity.ready && now - g_save_identity.at < std::chrono::seconds(3)) {
        return g_save_identity.key;
    }
    namespace fs = std::filesystem;
    const fs::path dir = app_folder() / "saves";
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        return {};
    }
    std::vector<std::string> names;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!fs::is_regular_file(it->path(), ec) || !save_filename(it->path().filename().string())) {
            continue;
        }
        names.push_back(it->path().filename().string());
    }
    return cached_save_identity(g_save_identity, now, names);
}

void set_disc_path(const std::filesystem::path& path) {
    stop_ps1_audio();
    disc::load(path);
    addons::set_disc_player(
        [](int disc_index) { return jukebox_track_count(disc_index); },
        [](int disc_index, int track) { return play_jukebox(disc_index, track); }
    );
}

std::filesystem::path disc_path() {
    return disc::copy_report().path;
}

const DiscReport& disc_report() {
    /* The report is copied into a function-local static so callers can hold a
     * reference until the next query. The audio thread does not use it. */
    static DiscReport report;
    report = disc::copy_report();
    return report;
}

void set_draw_distance(DrawDistance level) {
    g_draw_distance.store(static_cast<int>(level));
}

DrawDistance draw_distance() {
    return static_cast<DrawDistance>(g_draw_distance.load());
}

const char* draw_distance_name(DrawDistance level) {
    switch (level) {
    case DrawDistance::Low: return "Low";
    case DrawDistance::Medium: return "Medium";
    case DrawDistance::Off:
    default: return "Off";
    }
}

bool set_draw_distance_name(const std::string& name) {
    if (name == "Low") {
        set_draw_distance(DrawDistance::Low);
        return true;
    }
    if (name == "Medium") {
        set_draw_distance(DrawDistance::Medium);
        return true;
    }
    if (name == "Off") {
        set_draw_distance(DrawDistance::Off);
        return true;
    }
    return false;
}

void set_texture_budget(TextureBudget budget) {
    g_texture_budget.store(static_cast<int>(budget));
    g_pack_generation.fetch_add(1);
}

TextureBudget texture_budget() {
    return static_cast<TextureBudget>(g_texture_budget.load());
}

const char* texture_budget_name(TextureBudget budget) {
    switch (budget) {
    case TextureBudget::Mb256: return "256 MB";
    case TextureBudget::Mb1024: return "1 GB";
    case TextureBudget::Unlimited: return "Unlimited";
    case TextureBudget::Mb512:
    default: return "512 MB";
    }
}

bool set_texture_budget_name(const std::string& name) {
    if (name == "256 MB") {
        set_texture_budget(TextureBudget::Mb256);
        return true;
    }
    if (name == "512 MB") {
        set_texture_budget(TextureBudget::Mb512);
        return true;
    }
    if (name == "1 GB") {
        set_texture_budget(TextureBudget::Mb1024);
        return true;
    }
    if (name == "Unlimited") {
        set_texture_budget(TextureBudget::Unlimited);
        return true;
    }
    return false;
}

uint64_t texture_budget_bytes(TextureBudget budget) {
    switch (budget) {
    case TextureBudget::Mb256: return 256ull << 20;
    case TextureBudget::Mb1024: return 1024ull << 20;
    case TextureBudget::Unlimited: return UINT64_MAX;
    case TextureBudget::Mb512:
    default: return 512ull << 20;
    }
}

uint64_t texture_pack_generation() {
    return g_pack_generation.load();
}

std::vector<TexturePackCandidate> select_texture_packs(std::vector<TexturePackCandidate> packs, uint64_t budget_bytes) {
    std::sort(packs.begin(), packs.end(), [](const TexturePackCandidate& a, const TexturePackCandidate& b) {
        if (a.bytes != b.bytes) {
            return a.bytes < b.bytes;
        }
        return a.path.generic_string() < b.path.generic_string();
    });
    std::vector<TexturePackCandidate> chosen;
    uint64_t used = 0;
    for (const TexturePackCandidate& pack : packs) {
        if (pack.bytes == 0) {
            continue;
        }
        if (budget_bytes != UINT64_MAX && (pack.bytes > budget_bytes || used > budget_bytes - pack.bytes)) {
            continue;
        }
        chosen.push_back(pack);
        if (budget_bytes != UINT64_MAX) {
            used += pack.bytes;
        }
    }
    return chosen;
}

bool hash_named_texture(const std::filesystem::path& path, std::string& stem) {
    const std::string name = path.filename().string();
    const auto dot = name.find('.');
    if (dot != 16) {
        return false;
    }
    std::string ext = name.substr(dot);
    for (char& ch : ext) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (ext != ".png" && ext != ".dds") {
        return false;
    }
    stem = name.substr(0, 16);
    for (char& ch : stem) {
        if (std::isxdigit(static_cast<unsigned char>(ch)) == 0) {
            return false;
        }
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return true;
}

/* Stream replacements are fetched after the first upload of a hash. A texture
 * that is uploaded once stays on the native image if that fetch is cleared.
 * Preload finishes the file before the display list continues, so the first
 * upload already sees it. Writing the index must not bump the pack generation:
 * this runs inside the load, and a bump reloads on the next frame and drops
 * the in-flight request. */
std::string hash_pack_index_text(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string textures;
    for (const auto& file : files) {
        if (!textures.empty()) {
            textures += ",\n";
        }
        textures += "    {\"path\":\"" + file.first + "\",\"hashes\":{\"rt64\":\"" + file.second + "\",\"rice\":\"\"}}";
    }
    return "{\n  \"configuration\":{\"configurationVersion\":3,\"autoPath\":\"rt64\",\"defaultOperation\":\"preload\",\"defaultShift\":\"half\",\"hashVersion\":5},\n"
        "  \"textures\":[\n" + textures + "\n  ]\n}\n";
}

bool generated_stream_index(const std::string& existing) {
    return existing.find("operationFilters") == std::string::npos
        && existing.find("\"hashVersion\":5") != std::string::npos
        && existing.find("\"defaultOperation\":\"stream\"") != std::string::npos;
}

void ensure_hash_pack_index(const std::filesystem::path& directory) {
    std::error_code ec;
    std::vector<std::pair<std::string, std::string>> files;
    for (std::filesystem::directory_iterator it(directory, ec), end; !ec && it != end && files.size() < 4000; it.increment(ec)) {
        if (!it->is_regular_file()) {
            continue;
        }
        std::string stem;
        if (!hash_named_texture(it->path(), stem)) {
            continue;
        }
        files.emplace_back(it->path().filename().generic_string(), stem);
    }
    if (files.empty()) {
        return;
    }
    std::sort(files.begin(), files.end());
    const std::string desired = hash_pack_index_text(files);
    const auto index = directory / "rt64.json";
    if (std::filesystem::exists(index, ec)) {
        std::ifstream in(index, std::ios::binary);
        const std::string existing((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (existing == desired || !generated_stream_index(existing)) {
            return;
        }
    }
    std::ofstream out(index, std::ios::binary | std::ios::trunc);
    out << desired;
}

std::vector<std::filesystem::path> active_texture_pack_paths() {
    std::vector<TexturePackCandidate> found;
    const auto root = g_app_folder / "texture_packs";
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) {
        return {};
    }
    int files_left = 4000;
    for (std::filesystem::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const auto path = it->path();
        std::string ext = path.extension().string();
        for (char& ch : ext) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        const bool pack = std::filesystem::is_directory(path, ec) || ext == ".rtz" || ext == ".zip";
        if (!pack) {
            continue;
        }
        if (std::filesystem::is_directory(path, ec)) {
            ensure_hash_pack_index(path);
        }
        TexturePackCandidate candidate;
        candidate.path = path;
        int remaining = files_left;
        candidate.bytes = directory_bytes(path, 0, remaining);
        files_left = remaining;
        found.push_back(candidate);
        if (files_left <= 0) {
            break;
        }
    }
    const auto chosen = select_texture_packs(found, texture_budget_bytes(texture_budget()));
    std::vector<std::filesystem::path> paths;
    paths.reserve(chosen.size());
    for (const TexturePackCandidate& pack : chosen) {
        paths.push_back(pack.path);
    }
    return paths;
}

void set_ps1_music_enabled(bool enabled) {
    g_ps1_music.store(enabled);
    if (!enabled) {
        stop_ps1_audio();
    }
}

bool ps1_music_enabled() {
    return g_ps1_music.load();
}

void set_cutscene_skip_enabled(bool enabled) {
    g_cutscene_skip.store(enabled);
    if (!enabled) {
        g_skip_request.store(false);
    }
}

bool cutscene_skip_enabled() {
    return g_cutscene_skip.load();
}

void request_cutscene_skip() {
    /* Backspace and the controller Back button call this. The option defaults
     * off. While it is on, the only effect is to finish a fade that is already
     * on screen. The intro script advance is not identified, so this does not
     * skip the cutscene. */
    if (g_cutscene_skip.load()) {
        g_skip_request.store(true);
    }
}

bool consume_cutscene_skip() {
    if (!g_cutscene_skip.load()) {
        g_skip_request.store(false);
        return false;
    }
    return g_skip_request.exchange(false);
}

void set_cutscene_active(bool active) {
    g_cutscene_active.store(active);
}

bool cutscene_active() {
    return g_cutscene_active.load();
}

uint32_t patch_flags() {
    uint32_t flags = REMASTER_FLAG_SEAMS | REMASTER_FLAG_WIDESCREEN | REMASTER_FLAG_CUTSCENE_SYNC |
        REMASTER_FLAG_PARTICLES | REMASTER_FLAG_LOADING_FADES | REMASTER_FLAG_TEXTURE_FILTER |
        REMASTER_FLAG_INTERPOLATION;
    if (draw_distance() != DrawDistance::Off) {
        flags |= REMASTER_FLAG_DRAW_DISTANCE;
    }
    if (cutscene_skip_enabled()) {
        flags |= REMASTER_FLAG_CUTSCENE_SKIP;
    }
    return flags;
}

int fade_steps() {
    return motion_comfort() ? 8 : 4;
}

int bilerp_mode() {
    /* G_EX_BILERP_ALL. Point-sampled textures are filtered with the rest. */
    return 2;
}

void adjust_fog(int16_t& start, int16_t& end) {
    const DrawDistance level = draw_distance();
    const int lamp = lantern_fog_bonus();
    if (level == DrawDistance::Off && lamp <= 0) {
        return;
    }
    int fog_start = start;
    int fog_end = end;
    if (fog_start < 0) {
        fog_start = 0;
    }
    if (fog_end < 0) {
        fog_end = 0;
    }
    if (fog_end > 1000) {
        fog_end = 1000;
    }
    if (fog_start > fog_end) {
        fog_start = fog_end;
    }
    if (fog_end <= fog_start) {
        if (fog_start < 1000) {
            fog_end = fog_start + 1;
        } else {
            fog_start = 999;
            fog_end = 1000;
        }
    }
    /* Low is a small, fill-rate-friendly push. Medium goes further and is still capped. */
    int extra = 0;
    if (level != DrawDistance::Off) {
        const int scale_q8 = level == DrawDistance::Low ? 294 : 346;
        extra = ((fog_end - fog_start) * (scale_q8 - 256)) / 256;
        if (extra < 0) {
            extra = 0;
        }
        if (extra > 400) {
            extra = 400;
        }
    }
    fog_end += extra + lamp;
    if (fog_end > 1000) {
        fog_end = 1000;
    }
    if (fog_end <= fog_start) {
        fog_start = fog_end > 0 ? fog_end - 1 : 0;
        fog_end = fog_start + 1;
    }
    start = static_cast<int16_t>(fog_start);
    end = static_cast<int16_t>(fog_end);
}

int widescreen_scale_q8(float window_aspect) {
    constexpr float kOriginal = 4.0f / 3.0f;
    if (!(window_aspect > kOriginal + 0.02f)) {
        return 256;
    }
    float scale = kOriginal / window_aspect;
    /* Keep extreme ultrawide from opening the frustum without limit. 16:10 and 16:9 are unchanged. */
    if (scale < 0.50f) {
        scale = 0.50f;
    }
    if (scale > 1.0f) {
        scale = 1.0f;
    }
    return std::clamp(static_cast<int>(scale * 256.0f + 0.5f), 128, 256);
}

int guest_half_offset(int element) {
    return (element * 2) ^ 2;
}

int16_t read_guest_s16(const uint8_t* bytes, int element) {
    uint16_t raw = 0;
    std::memcpy(&raw, bytes + guest_half_offset(element), sizeof(raw));
    return static_cast<int16_t>(raw);
}

void write_guest_s16(uint8_t* bytes, int element, uint16_t raw) {
    std::memcpy(bytes + guest_half_offset(element), &raw, sizeof(raw));
}

bool scale_projection_matrix(void* mtx64, int scale_q8) {
    if (mtx64 == nullptr || scale_q8 == 256) {
        return false;
    }
    scale_q8 = std::clamp(scale_q8, 128, 256);
    auto* bytes = static_cast<uint8_t*>(mtx64);
    /* Guest halfwords sit at offset^2, so a plain load of the first pair reads m01. */
    const int16_t m00 = read_guest_s16(bytes, 0);
    const int16_t m01 = read_guest_s16(bytes, 1);
    const int16_t m02 = read_guest_s16(bytes, 2);
    const int16_t m03 = read_guest_s16(bytes, 3);
    const uint16_t frac = static_cast<uint16_t>(read_guest_s16(bytes, 16));
    if (m01 != 0 || m02 != 0 || m03 != 0 || m00 == 0) {
        return false;
    }
    if (m00 > 32 || m00 < -32) {
        return false;
    }
    const int32_t fixed = (static_cast<int32_t>(m00) << 16) | frac;
    const int64_t scaled = (static_cast<int64_t>(fixed) * scale_q8) / 256;
    if (scaled > 0x7FFFFFFFLL || scaled < -0x80000000LL) {
        return false;
    }
    const auto result = static_cast<int32_t>(scaled);
    write_guest_s16(bytes, 0, static_cast<uint16_t>(static_cast<int16_t>(result >> 16)));
    write_guest_s16(bytes, 16, static_cast<uint16_t>(result & 0xFFFF));
    return true;
}

WindowFit fit_window_to_display(int desired_w, int desired_h, int display_w, int display_h) {
    WindowFit fit;
    fit.width = desired_w;
    fit.height = desired_h;
    if (display_w <= 0 || display_h <= 0) {
        return fit;
    }
    int max_w = display_w;
    int max_h = display_h;
    if (display_w > 400) {
        max_w = display_w - 32;
    }
    if (display_h > 300) {
        max_h = display_h - 64;
    }
    if (fit.width > max_w) {
        fit.width = max_w;
        fit.clamped = true;
    }
    if (fit.height > max_h) {
        fit.height = max_h;
        fit.clamped = true;
    }
    if (fit.width < 1) {
        fit.width = 1;
    }
    if (fit.height < 1) {
        fit.height = 1;
    }
    return fit;
}

void request_field_save() {
    std::lock_guard<std::mutex> lock(g_identity_mu);
    g_last_autosave = {};
}

void tick_autosave() {
#ifdef MM64R_RESEARCH
    if (mm64r::warp_blocks_save()) {
        return;
    }
#endif
    std::lock_guard<std::mutex> lock(g_identity_mu);
    if (g_app_folder.empty()) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (g_last_autosave.time_since_epoch().count() != 0 && now - g_last_autosave < std::chrono::seconds(60)) {
        return;
    }
    g_last_autosave = now;
    std::error_code ec;
    std::vector<std::filesystem::path> saves;
    auto consider = [&](const std::filesystem::path& path) {
        if (std::filesystem::is_regular_file(path, ec) && is_save_name(path)) {
            saves.push_back(path);
        }
    };
    const auto save_dir = g_app_folder / "saves";
    if (std::filesystem::is_directory(save_dir, ec)) {
        for (std::filesystem::directory_iterator it(save_dir, ec), end; !ec && it != end; it.increment(ec)) {
            consider(it->path());
        }
    }
    if (saves.empty()) {
        return;
    }
    std::string signature;
    for (const auto& save : saves) {
        const auto bytes = save.u8string();
        signature.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        signature.push_back(':');
        const auto size = std::filesystem::file_size(save, ec);
        signature += ec ? std::string("err") : std::to_string(size);
        signature.push_back(':');
        const auto stamp = std::filesystem::last_write_time(save, ec);
        /* libc++'s file clock count is not a type std::to_string accepts. */
        const auto ticks = static_cast<long long>(stamp.time_since_epoch().count());
        signature += ec ? std::string("err") : std::to_string(ticks);
        signature.push_back(';');
        ec.clear();
    }
    const auto dest_root = g_app_folder / "autosave";
    if (signature == g_autosave_signature && std::filesystem::is_directory(dest_root / "slot0", ec)) {
        return;
    }
    ec.clear();
    const auto staging = dest_root / "slot_next";
    std::filesystem::remove_all(staging, ec);
    std::filesystem::create_directories(staging, ec);
    uint64_t budget = 32ull << 20;
    bool copied = true;
    for (const auto& save : saves) {
        std::filesystem::path relative = save.lexically_relative(g_app_folder);
        if (relative.empty() || *relative.begin() == "..") {
            relative = save.filename();
        }
        if (!copy_file_limited(save, staging / relative, budget)) {
            copied = false;
            break;
        }
    }
    if (!copied) {
        std::filesystem::remove_all(staging, ec);
        return;
    }
    std::filesystem::remove_all(dest_root / "slot3", ec);
    ec.clear();
    std::filesystem::rename(dest_root / "slot2", dest_root / "slot3", ec);
    ec.clear();
    std::filesystem::rename(dest_root / "slot1", dest_root / "slot2", ec);
    ec.clear();
    std::filesystem::rename(dest_root / "slot0", dest_root / "slot1", ec);
    ec.clear();
    std::filesystem::rename(staging, dest_root / "slot0", ec);
    if (ec) {
        std::filesystem::rename(dest_root / "slot1", dest_root / "slot0", ec);
        return;
    }
    g_autosave_signature = signature;
}

} // namespace remaster
