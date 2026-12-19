#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace ps2::rollback {

struct PacketInput {
    std::uint16_t buttons = 0;
    std::array<std::uint8_t, 4> axes{0x80, 0x80, 0x80, 0x80};
    std::uint8_t l2 = 0xFF, r2 = 0xFF;
    bool connected = true;
    bool operator==(const PacketInput &) const = default;
};

struct InputPacket {
    std::uint64_t session = 0;
    std::uint64_t frame = 0;
    PacketInput input;
    bool operator==(const InputPacket &) const = default;
};

inline constexpr std::size_t kInputPacketSize = 32;

// Fixed-width little-endian wire format: magic/version/flags/reserved, session,
// frame, buttons, four axes and two pressure values.
inline std::array<std::uint8_t, kInputPacketSize> encode_input_packet(const InputPacket &packet) {
    std::array<std::uint8_t, kInputPacketSize> bytes{};
    bytes[0] = 'P';
    bytes[1] = '2';
    bytes[2] = 'I';
    bytes[3] = 'N';
    bytes[4] = 1;
    bytes[5] = packet.input.connected ? 1 : 0;
    const auto put_u64 = [&bytes](std::size_t offset, std::uint64_t value) {
        for (unsigned i = 0; i < 8; ++i) bytes[offset + i] = static_cast<std::uint8_t>(value >> (i * 8));
    };
    put_u64(8, packet.session);
    put_u64(16, packet.frame);
    bytes[24] = static_cast<std::uint8_t>(packet.input.buttons);
    bytes[25] = static_cast<std::uint8_t>(packet.input.buttons >> 8);
    for (std::size_t i = 0; i < packet.input.axes.size(); ++i) bytes[26 + i] = packet.input.axes[i];
    bytes[30] = packet.input.l2;
    bytes[31] = packet.input.r2;
    return bytes;
}

inline bool decode_input_packet(std::span<const std::uint8_t> bytes, InputPacket &packet) {
    if (bytes.size() != kInputPacketSize || bytes[0] != 'P' || bytes[1] != '2' || bytes[2] != 'I' ||
        bytes[3] != 'N' || bytes[4] != 1 || (bytes[5] & 0xFE) != 0 || bytes[6] != 0 || bytes[7] != 0)
        return false;

    InputPacket decoded;
    const auto get_u64 = [&bytes](std::size_t offset) {
        std::uint64_t value = 0;
        for (unsigned i = 0; i < 8; ++i) value |= static_cast<std::uint64_t>(bytes[offset + i]) << (i * 8);
        return value;
    };
    decoded.session = get_u64(8);
    decoded.frame = get_u64(16);
    decoded.input.buttons = static_cast<std::uint16_t>(bytes[24] | (static_cast<std::uint16_t>(bytes[25]) << 8));
    for (std::size_t i = 0; i < decoded.input.axes.size(); ++i) decoded.input.axes[i] = bytes[26 + i];
    decoded.input.l2 = bytes[30];
    decoded.input.r2 = bytes[31];
    decoded.input.connected = (bytes[5] & 1) != 0;
    if (!decoded.session) return false;
    packet = decoded;
    return true;
}

struct StateHashPacket {
    std::uint64_t session = 0;
    std::uint64_t frame = 0;
    std::uint64_t hash = 0;
    bool operator==(const StateHashPacket &) const = default;
};

inline constexpr std::size_t kStateHashPacketSize = 32;

inline std::array<std::uint8_t, kStateHashPacketSize> encode_state_hash_packet(const StateHashPacket &packet) {
    std::array<std::uint8_t, kStateHashPacketSize> bytes{};
    bytes[0] = 'P';
    bytes[1] = '2';
    bytes[2] = 'H';
    bytes[3] = 'S';
    bytes[4] = 1;
    const auto put_u64 = [&bytes](std::size_t offset, std::uint64_t value) {
        for (unsigned i = 0; i < 8; ++i) bytes[offset + i] = static_cast<std::uint8_t>(value >> (i * 8));
    };
    put_u64(8, packet.session);
    put_u64(16, packet.frame);
    put_u64(24, packet.hash);
    return bytes;
}

inline bool decode_state_hash_packet(std::span<const std::uint8_t> bytes, StateHashPacket &packet) {
    if (bytes.size() != kStateHashPacketSize || bytes[0] != 'P' || bytes[1] != '2' || bytes[2] != 'H' ||
        bytes[3] != 'S' || bytes[4] != 1 || bytes[5] || bytes[6] || bytes[7])
        return false;
    StateHashPacket decoded;
    const auto get_u64 = [&bytes](std::size_t offset) {
        std::uint64_t value = 0;
        for (unsigned i = 0; i < 8; ++i) value |= static_cast<std::uint64_t>(bytes[offset + i]) << (i * 8);
        return value;
    };
    decoded.session = get_u64(8);
    decoded.frame = get_u64(16);
    decoded.hash = get_u64(24);
    if (!decoded.session) return false;
    packet = decoded;
    return true;
}

inline constexpr std::size_t kMaxInputBatchSize = 8;
inline constexpr std::size_t kInputBatchHeaderSize = 16;
inline constexpr std::size_t kInputBatchEntrySize = 18;

// Bundles recent frame inputs so a lost datagram can be recovered from a later
// packet. Entries must be strictly increasing and belong to the same session.
inline std::vector<std::uint8_t> encode_input_batch(std::uint64_t session, std::span<const InputPacket> packets) {
    if (!session || packets.empty() || packets.size() > kMaxInputBatchSize) return {};
    for (std::size_t i = 0; i < packets.size(); ++i)
        if (packets[i].session != session || (i && packets[i - 1].frame >= packets[i].frame)) return {};

    std::vector<std::uint8_t> bytes(kInputBatchHeaderSize + packets.size() * kInputBatchEntrySize);
    bytes[0] = 'P';
    bytes[1] = '2';
    bytes[2] = 'I';
    bytes[3] = 'B';
    bytes[4] = 1;
    bytes[5] = static_cast<std::uint8_t>(packets.size());
    for (unsigned i = 0; i < 8; ++i) bytes[8 + i] = static_cast<std::uint8_t>(session >> (i * 8));
    for (std::size_t i = 0; i < packets.size(); ++i) {
        const auto encoded = encode_input_packet(packets[i]);
        const std::size_t offset = kInputBatchHeaderSize + i * kInputBatchEntrySize;
        std::copy(encoded.begin() + 16, encoded.end(), bytes.begin() + offset);
        bytes[offset + 16] = encoded[5];
    }
    return bytes;
}

inline bool decode_input_batch(std::span<const std::uint8_t> bytes, std::vector<InputPacket> &packets) {
    if (bytes.size() < kInputBatchHeaderSize || bytes[0] != 'P' || bytes[1] != '2' || bytes[2] != 'I' ||
        bytes[3] != 'B' || bytes[4] != 1 || !bytes[5] || bytes[5] > kMaxInputBatchSize || bytes[6] || bytes[7])
        return false;
    const std::size_t count = bytes[5];
    if (bytes.size() != kInputBatchHeaderSize + count * kInputBatchEntrySize) return false;
    std::uint64_t session = 0;
    for (unsigned i = 0; i < 8; ++i) session |= static_cast<std::uint64_t>(bytes[8 + i]) << (i * 8);
    if (!session) return false;

    std::vector<InputPacket> decoded;
    decoded.reserve(count);
    std::uint64_t previous_frame = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t offset = kInputBatchHeaderSize + i * kInputBatchEntrySize;
        const auto *entry = bytes.data() + offset;
        InputPacket packet;
        packet.session = session;
        for (unsigned byte = 0; byte < 8; ++byte)
            packet.frame |= static_cast<std::uint64_t>(entry[byte]) << (byte * 8);
        packet.input.buttons = static_cast<std::uint16_t>(entry[8] | (static_cast<std::uint16_t>(entry[9]) << 8));
        for (std::size_t axis = 0; axis < packet.input.axes.size(); ++axis) packet.input.axes[axis] = entry[10 + axis];
        packet.input.l2 = entry[14];
        packet.input.r2 = entry[15];
        if ((entry[16] & 0xFE) || entry[17] || (i && previous_frame >= packet.frame)) return false;
        packet.input.connected = (entry[16] & 1) != 0;
        previous_frame = packet.frame;
        decoded.push_back(packet);
    }
    packets = std::move(decoded);
    return true;
}

inline std::uint64_t state_hash(std::span<const std::uint8_t> bytes) {
    std::uint64_t hash = 14695981039346656037ull;
    for (const std::uint8_t byte : bytes) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return hash;
}

class RestoreAttemptGate {
public:
    bool should_attempt(std::uint64_t head) const {
        std::lock_guard<std::mutex> hold(mutex_);
        return !last_attempt_head_ || *last_attempt_head_ != head;
    }

    void mark_attempt(std::uint64_t head) {
        std::lock_guard<std::mutex> hold(mutex_);
        last_attempt_head_ = head;
    }
    void reset() {
        std::lock_guard<std::mutex> hold(mutex_);
        last_attempt_head_.reset();
    }

private:
    mutable std::mutex mutex_;
    std::optional<std::uint64_t> last_attempt_head_;
};

class ReplayRange {
public:
    bool begin(std::uint64_t restored_frame, std::uint64_t previous_head) {
        if (previous_head <= restored_frame) {
            end_frame_ = 0;
            return false;
        }
        end_frame_ = previous_head;
        return true;
    }

    bool finish_frame(std::uint64_t frame) {
        if (!end_frame_ || frame < end_frame_) return false;
        end_frame_ = 0;
        return true;
    }

    void cancel() { end_frame_ = 0; }
    bool active() const { return end_frame_ != 0; }
    std::uint64_t end_frame() const { return end_frame_; }

private:
    std::uint64_t end_frame_ = 0;
};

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
        next.hash = state_hash(image);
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
        const auto target = find_frame(frame);
        return target && materialize(*target, image);
    }

    bool hash(std::uint64_t frame, std::uint64_t &result) const {
        const auto target = find_frame(frame);
        if (!target) return false;
        result = snapshots_[*target].hash;
        return true;
    }

    bool restore_at_or_before(std::uint64_t frame, std::uint64_t &restored_frame, std::vector<std::uint8_t> &image) const {
        if (snapshots_.empty() || !snapshots_.front().full) return false;
        std::size_t target = snapshots_.size();
        for (std::size_t i = snapshots_.size(); i > 0; --i) {
            if (snapshots_[i - 1].frame <= frame) {
                target = i - 1;
                break;
            }
        }
        if (target == snapshots_.size() || !materialize(target, image)) return false;
        restored_frame = snapshots_[target].frame;
        return true;
    }

    bool discard_after(std::uint64_t frame) {
        const auto target = find_frame(frame);
        if (!target || !materialize(*target, shadow_)) return false;
        while (snapshots_.size() > *target + 1) {
            used_bytes_ -= snapshots_.back().data.size();
            snapshots_.pop_back();
        }
        captures_since_full_ = 0;
        for (std::size_t i = snapshots_.size(); i > 0 && !snapshots_[i - 1].full; --i) ++captures_since_full_;
        return true;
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
        std::uint64_t hash = 0;
        std::size_t size = 0;
        bool full = false;
        std::vector<std::uint8_t> data;
    };

    std::optional<std::size_t> find_frame(std::uint64_t frame) const {
        for (std::size_t i = 0; i < snapshots_.size(); ++i)
            if (snapshots_[i].frame == frame) return i;
        return std::nullopt;
    }

    bool materialize(std::size_t target, std::vector<std::uint8_t> &image) const {
        if (target >= snapshots_.size() || snapshots_.empty() || !snapshots_.front().full) return false;
        image = snapshots_.front().data;
        for (std::size_t i = 1; i <= target; ++i) {
            const Snapshot &snapshot = snapshots_[i];
            if (snapshot.full) image = snapshot.data;
            else if (!apply_delta(snapshot, image)) return false;
        }
        return image.size() == snapshots_[target].size;
    }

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
    struct RemoteFrame {
        std::uint64_t frame;
        Input input;
    };

    explicit InputHistory(std::size_t frame_limit) : frame_limit_(frame_limit) {}
    void set_prediction_seed(const Input &input) {
        prediction_seed_ = input;
        if (!has_pruned_remote_) pruned_remote_ = input;
    }
    void set_frame_anchor(std::uint64_t frame) {
        update_newest(frame);
        prune();
    }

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
        const auto existing = frames_.find(frame);
        if (existing != frames_.end() && existing->second.has_remote && existing->second.remote != input) return false;
        apply_remote(frame, input);
        update_newest(frame);
        prune();
        return true;
    }

    bool receive_remote_batch(std::span<const RemoteFrame> inputs) {
        if (inputs.empty() || inputs.size() > frame_limit_) return false;
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            if (!frame_in_window(inputs[i].frame) || (i && inputs[i - 1].frame >= inputs[i].frame)) return false;
            const auto existing = frames_.find(inputs[i].frame);
            if (existing != frames_.end() && existing->second.has_remote && existing->second.remote != inputs[i].input)
                return false;
        }
        if (inputs.back().frame - inputs.front().frame >= frame_limit_) return false;
        for (const RemoteFrame &input : inputs) {
            apply_remote(input.frame, input.input);
            update_newest(input.frame);
        }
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

    bool local_inputs_for_batch(std::uint64_t newest_frame, std::size_t count, std::vector<RemoteFrame> &inputs) const {
        if (!count || count > kMaxInputBatchSize || count > frame_limit_ || newest_frame < count - 1) return false;
        const std::uint64_t first_frame = newest_frame - (count - 1);
        std::vector<RemoteFrame> batch;
        batch.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint64_t frame = first_frame + i;
            const auto entry = frames_.find(frame);
            if (entry == frames_.end() || !entry->second.has_local) return false;
            batch.push_back({frame, entry->second.local});
        }
        inputs = std::move(batch);
        return true;
    }

    bool has_local_range(std::uint64_t first_frame, std::uint64_t last_frame) const {
        if (last_frame < first_frame) return true;
        if (last_frame - first_frame >= frame_limit_) return false;
        for (std::uint64_t frame = first_frame;; ++frame) {
            const auto entry = frames_.find(frame);
            if (entry == frames_.end() || !entry->second.has_local) return false;
            if (frame == last_frame) return true;
        }
    }

    std::optional<std::uint64_t> take_rollback_frame() {
        auto frame = rollback_frame_;
        rollback_frame_.reset();
        return frame;
    }

    std::optional<std::uint64_t> pending_rollback_frame() const { return rollback_frame_; }

    std::optional<std::uint64_t> take_expired_rollback_frame() {
        auto frame = expired_rollback_frame_;
        expired_rollback_frame_.reset();
        return frame;
    }

    void acknowledge_rollback_frame(std::uint64_t frame) {
        if (rollback_frame_ && *rollback_frame_ == frame) rollback_frame_.reset();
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
        expired_rollback_frame_.reset();
        newest_frame_ = 0;
        have_newest_ = false;
        pruned_remote_ = prediction_seed_;
        has_pruned_remote_ = false;
    }

    std::size_t size() const { return frames_.size(); }
    std::uint64_t oldest_frame() const { return frames_.empty() ? 0 : frames_.begin()->first; }
    std::uint64_t newest_frame() const { return have_newest_ ? newest_frame_ : 0; }

private:
    struct Entry {
        Input local{}, remote{}, predicted_remote{};
        bool has_local = false, has_remote = false, simulated = false;
    };

    void apply_remote(std::uint64_t frame, const Input &input) {
        Entry &entry = frames_[frame];
        if (!entry.has_remote && entry.simulated && entry.predicted_remote != input)
            rollback_frame_ = rollback_frame_ ? std::min(*rollback_frame_, frame) : frame;
        entry.remote = input;
        entry.has_remote = true;
    }

    Input predicted_remote(std::uint64_t frame) const {
        auto prior = frames_.lower_bound(frame);
        while (prior != frames_.begin()) {
            --prior;
            if (prior->second.has_remote) return prior->second.remote;
        }
        return pruned_remote_;
    }

    void update_newest(std::uint64_t frame) {
        if (!have_newest_ || frame > newest_frame_) newest_frame_ = frame;
        have_newest_ = true;
    }

    bool frame_in_window(std::uint64_t frame) const {
        if (!frame_limit_) return false;
        if (!have_newest_) return true;
        if (frame > newest_frame_) return frame - newest_frame_ < frame_limit_;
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
            if (rollback_frame_ && *rollback_frame_ == frames_.begin()->first) {
                if (expired_rollback_frame_)
                    *expired_rollback_frame_ = std::min(*expired_rollback_frame_, *rollback_frame_);
                else
                    expired_rollback_frame_ = rollback_frame_;
                rollback_frame_.reset();
            }
            if (frames_.begin()->second.has_remote) {
                pruned_remote_ = frames_.begin()->second.remote;
                has_pruned_remote_ = true;
            }
            frames_.erase(frames_.begin());
        }
    }

    std::size_t frame_limit_;
    Input prediction_seed_{};
    Input pruned_remote_{};
    bool has_pruned_remote_ = false;
    std::map<std::uint64_t, Entry> frames_;
    std::optional<std::uint64_t> rollback_frame_;
    std::optional<std::uint64_t> expired_rollback_frame_;
    std::uint64_t newest_frame_ = 0;
    bool have_newest_ = false;
};

} // namespace ps2::rollback
