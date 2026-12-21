#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>

namespace ps2::gs::gpu::detail {

struct UploadCacheDescriptor {
    std::uint32_t dbp, dbw, dpsm, dsax, dsay, rrw, total, done, pixels, lead_bits;
    std::size_t bytes;

    bool operator==(const UploadCacheDescriptor &) const = default;
};

struct UploadCacheDescriptorHash {
    std::size_t operator()(const UploadCacheDescriptor &upload) const {
        std::size_t hash = upload.dbp;
        const auto combine = [&hash](std::size_t value) {
            hash ^= value + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2);
        };
        combine(upload.dbw);
        combine(upload.dpsm);
        combine(upload.dsax);
        combine(upload.dsay);
        combine(upload.rrw);
        combine(upload.total);
        combine(upload.done);
        combine(upload.pixels);
        combine(upload.lead_bits);
        combine(upload.bytes);
        return hash;
    }
};

class UploadCachePolicy {
public:
    bool should_hash(const UploadCacheDescriptor &upload) const {
        const auto it = history_.find(upload);
        return it == history_.end() || !it->second.changing;
    }

    bool observe(const UploadCacheDescriptor &upload, std::uint64_t content_key) {
        const auto [it, inserted] = history_.try_emplace(upload, Entry{content_key, false});
        if (inserted) {
            if (history_.size() > kMaxDescriptors) history_.clear();
            return true;
        }
        if (it->second.changing) return false;
        if (it->second.content_key != content_key) {
            it->second.changing = true;
            return false;
        }
        return true;
    }

    void clear() { history_.clear(); }

private:
    struct Entry {
        std::uint64_t content_key;
        bool changing;
    };

    static constexpr std::size_t kMaxDescriptors = 65536;
    std::unordered_map<UploadCacheDescriptor, Entry, UploadCacheDescriptorHash> history_;
};

}  // namespace ps2::gs::gpu::detail
