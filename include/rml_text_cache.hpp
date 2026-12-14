#ifndef RML_TEXT_CACHE_HPP
#define RML_TEXT_CACHE_HPP

#include <cstddef>
#include <string>
#include <unordered_map>

namespace recompui {

struct RmlTextKey {
    uint32_t context = 0;
    uint32_t resource = 0;
    const void* element = nullptr;
    bool operator==(const RmlTextKey& other) const {
        return context == other.context && resource == other.resource && element == other.element;
    }
};

struct RmlTextKeyHash {
    size_t operator()(const RmlTextKey& key) const {
        size_t hash = std::hash<uint32_t>{}(key.context);
        hash ^= std::hash<uint32_t>{}(key.resource) + 0x9e3779b9u + (hash << 6) + (hash >> 2);
        hash ^= std::hash<const void*>{}(key.element) + 0x9e3779b9u + (hash << 6) + (hash >> 2);
        return hash;
    }
};

/* Remembers the last RML written to a live element. A reused slot with a new
 * element is a different key, so the same text is written again. The map drops
 * its entries once it is full, instead of growing for the life of the process. */
class RmlTextCache {
public:
    static constexpr size_t kCap = 256;

    explicit RmlTextCache(size_t cap = kCap) : cap_(cap == 0 ? 1 : cap) {}

    void clear() { entries_.clear(); }
    size_t size() const { return entries_.size(); }

    bool already_set(const RmlTextKey& key, const std::string& text) {
        const auto found = entries_.find(key);
        if (found != entries_.end()) {
            if (found->second == text) {
                return true;
            }
            found->second = text;
            return false;
        }
        if (entries_.size() >= cap_) {
            entries_.clear();
        }
        entries_.emplace(key, text);
        return false;
    }

private:
    size_t cap_;
    std::unordered_map<RmlTextKey, std::string, RmlTextKeyHash> entries_;
};

}

#endif
