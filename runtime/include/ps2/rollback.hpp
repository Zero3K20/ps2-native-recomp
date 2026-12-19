#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace ps2::rollback {

// Stores bounded snapshots as periodic full states and page deltas. Capture
// and restore should run on the emulation thread at the runtime's safe point.
class SnapshotRing {
public:
    SnapshotRing(std::size_t byte_limit, std::size_t frame_limit, std::size_t page_size = 4096,
                 std::size_t full_interval = 30)
        : byte_limit_(byte_limit), frame_limit_(frame_limit), page_size_(page_size), full_interval_(full_interval) {}

    bool capture(std::uint64_t frame, std::span<const std::uint8_t> image) {
        if (!frame_limit_ || !page_size_ || !full_interval_ || image.empty() || image.size() > byte_limit_) {
            clear();
            return false;
        }
        if (!snapshots_.empty() && frame <= snapshots_.back().frame) clear();

        Snapshot next;
        next.frame = frame;
        next.size = image.size();
        next.full = snapshots_.empty() || image.size() != shadow_.size() || captures_since_full_ >= full_interval_ - 1;
        if (next.full) {
            next.data.assign(image.begin(), image.end());
            shadow_.assign(image.begin(), image.end());
            captures_since_full_ = 0;
        } else {
            for (std::size_t offset = 0, page = 0; offset < image.size(); offset += page_size_, ++page) {
                const std::size_t length = std::min(page_size_, image.size() - offset);
                if (std::memcmp(image.data() + offset, shadow_.data() + offset, length) == 0) continue;
                if (page > UINT32_MAX) {
                    clear();
                    return false;
                }
                append_u32(next.data, static_cast<std::uint32_t>(page));
                next.data.insert(next.data.end(), image.begin() + offset, image.begin() + offset + length);
                std::memcpy(shadow_.data() + offset, image.data() + offset, length);
            }
            ++captures_since_full_;
            if (next.data.size() >= image.size()) {
                next.full = true;
                next.data.assign(image.begin(), image.end());
                captures_since_full_ = 0;
            }
        }

        used_bytes_ += next.data.size();
        snapshots_.push_back(std::move(next));
        trim();
        return !snapshots_.empty() && snapshots_.back().frame == frame;
    }

    bool restore(std::uint64_t frame, std::vector<std::uint8_t> &image) const {
        if (snapshots_.empty() || !snapshots_.front().full) return false;
        std::size_t target = snapshots_.size();
        for (std::size_t i = 0; i < snapshots_.size(); ++i) {
            if (snapshots_[i].frame == frame) {
                target = i;
                break;
            }
        }
        if (target == snapshots_.size()) return false;
        image = snapshots_.front().data;
        for (std::size_t i = 1; i <= target; ++i) {
            const Snapshot &snapshot = snapshots_[i];
            if (snapshot.full) image = snapshot.data;
            else if (!apply_delta(snapshot, image)) return false;
        }
        return image.size() == snapshots_[target].size;
    }

    void clear() {
        snapshots_.clear();
        shadow_.clear();
        used_bytes_ = 0;
        captures_since_full_ = 0;
    }

    std::size_t size() const { return snapshots_.size(); }
    std::size_t bytes_used() const { return used_bytes_; }
    std::uint64_t oldest_frame() const { return snapshots_.empty() ? 0 : snapshots_.front().frame; }
    std::uint64_t newest_frame() const { return snapshots_.empty() ? 0 : snapshots_.back().frame; }

private:
    struct Snapshot {
        std::uint64_t frame = 0;
        std::size_t size = 0;
        bool full = false;
        std::vector<std::uint8_t> data;
    };

    static void append_u32(std::vector<std::uint8_t> &out, std::uint32_t value) {
        for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
    }

    static bool read_u32(const std::vector<std::uint8_t> &in, std::size_t &at, std::uint32_t &value) {
        if (in.size() - at < 4) return false;
        value = 0;
        for (unsigned i = 0; i < 4; ++i) value |= static_cast<std::uint32_t>(in[at++]) << (i * 8);
        return true;
    }

    bool apply_delta(const Snapshot &snapshot, std::vector<std::uint8_t> &image) const {
        if (image.size() != snapshot.size) return false;
        std::size_t at = 0;
        while (at < snapshot.data.size()) {
            std::uint32_t page = 0;
            if (!read_u32(snapshot.data, at, page)) return false;
            const std::size_t offset = static_cast<std::size_t>(page) * page_size_;
            if (offset >= image.size()) return false;
            const std::size_t length = std::min(page_size_, image.size() - offset);
            if (length > snapshot.data.size() - at) return false;
            std::memcpy(image.data() + offset, snapshot.data.data() + at, length);
            at += length;
        }
        return true;
    }

    bool promote_second() {
        if (snapshots_.size() < 2) return false;
        if (!snapshots_[1].full) {
            std::vector<std::uint8_t> materialized = snapshots_.front().data;
            if (!apply_delta(snapshots_[1], materialized)) return false;
            used_bytes_ -= snapshots_[1].data.size();
            snapshots_[1].data = std::move(materialized);
            snapshots_[1].full = true;
            used_bytes_ += snapshots_[1].data.size();
        }
        return true;
    }

    void trim() {
        while (snapshots_.size() > frame_limit_ || used_bytes_ > byte_limit_) {
            if (snapshots_.size() <= 1 || !promote_second()) {
                clear();
                return;
            }
            used_bytes_ -= snapshots_.front().data.size();
            snapshots_.pop_front();
        }
    }

    std::size_t byte_limit_;
    std::size_t frame_limit_;
    std::size_t page_size_;
    std::size_t full_interval_;
    std::size_t captures_since_full_ = 0;
    std::size_t used_bytes_ = 0;
    std::vector<std::uint8_t> shadow_;
    std::deque<Snapshot> snapshots_;
};

// Frame-indexed local and remote input history. Missing remote input predicts
// the most recently known remote value; a late differing input identifies the
// earliest frame that must be rolled back and replayed.
template <typename Input>
class InputHistory {
    static_assert(std::is_default_constructible_v<Input> && std::is_copy_assignable_v<Input>);

public:
    explicit InputHistory(std::size_t frame_limit) : frame_limit_(frame_limit) {}
    void set_prediction_seed(const Input &input) { prediction_seed_ = input; }

    void set_local(std::uint64_t frame, const Input &input) {
        if (!frame_in_window(frame)) return;
        Entry &entry = frames_[frame];
        entry.local = input;
        entry.has_local = true;
        update_newest(frame);
        prune();
    }

    bool receive_remote(std::uint64_t frame, const Input &input) {
        if (!frame_in_window(frame)) return false;
        Entry &entry = frames_[frame];
        if (entry.simulated && entry.predicted_remote != input)
            rollback_frame_ = rollback_frame_ ? std::min(*rollback_frame_, frame) : frame;
        entry.remote = input;
        entry.has_remote = true;
        update_newest(frame);
        prune();
        return true;
    }

    bool inputs_for_simulation(std::uint64_t frame, Input &local, Input &remote) {
        auto it = frames_.find(frame);
        if (it == frames_.end() || !it->second.has_local) return false;
        Entry &entry = it->second;
        local = entry.local;
        if (entry.has_remote) {
            remote = entry.remote;
            entry.predicted_remote = entry.remote;
        } else {
            remote = predicted_remote(frame);
            entry.predicted_remote = remote;
        }
        entry.simulated = true;
        return true;
    }

    bool inputs_for_frame(std::uint64_t frame, Input &local, Input &remote) const {
        const auto it = frames_.find(frame);
        if (it == frames_.end() || !it->second.has_local) return false;
        local = it->second.local;
        remote = it->second.has_remote ? it->second.remote : predicted_remote(frame);
        return true;
    }

    std::optional<std::uint64_t> take_rollback_frame() {
        auto frame = rollback_frame_;
        rollback_frame_.reset();
        return frame;
    }

    // Keep received inputs, but mark simulated results at and after this frame
    // stale so they can be recomputed with corrected remote input.
    void rewind_from(std::uint64_t frame) {
        for (auto it = frames_.lower_bound(frame); it != frames_.end(); ++it) it->second.simulated = false;
        if (rollback_frame_ && *rollback_frame_ >= frame) rollback_frame_.reset();
    }

    void clear() {
        frames_.clear();
        rollback_frame_.reset();
        newest_frame_ = 0;
        have_newest_ = false;
    }

    std::size_t size() const { return frames_.size(); }
    std::uint64_t oldest_frame() const { return frames_.empty() ? 0 : frames_.begin()->first; }
    std::uint64_t newest_frame() const { return have_newest_ ? newest_frame_ : 0; }

private:
    struct Entry {
        Input local{}, remote{}, predicted_remote{};
        bool has_local = false, has_remote = false, simulated = false;
    };

    Input predicted_remote(std::uint64_t frame) const {
        auto prior = frames_.lower_bound(frame);
        while (prior != frames_.begin()) {
            --prior;
            if (prior->second.has_remote) return prior->second.remote;
        }
        return prediction_seed_;
    }

    void update_newest(std::uint64_t frame) {
        if (!have_newest_ || frame > newest_frame_) newest_frame_ = frame;
        have_newest_ = true;
    }

    bool frame_in_window(std::uint64_t frame) const {
        if (!frame_limit_) return false;
        if (!have_newest_ || frame > newest_frame_) return true;
        const std::uint64_t oldest = newest_frame_ >= frame_limit_ - 1 ? newest_frame_ - (frame_limit_ - 1) : 0;
        return frame >= oldest;
    }

    void prune() {
        if (!frame_limit_ || !have_newest_) {
            clear();
            return;
        }
        const std::uint64_t oldest = newest_frame_ >= frame_limit_ - 1 ? newest_frame_ - (frame_limit_ - 1) : 0;
        while (!frames_.empty() && frames_.begin()->first < oldest) {
            if (rollback_frame_ && *rollback_frame_ == frames_.begin()->first) rollback_frame_.reset();
            frames_.erase(frames_.begin());
        }
    }

    std::size_t frame_limit_;
    Input prediction_seed_{};
    std::map<std::uint64_t, Entry> frames_;
    std::optional<std::uint64_t> rollback_frame_;
    std::uint64_t newest_frame_ = 0;
    bool have_newest_ = false;
};

} // namespace ps2::rollback
