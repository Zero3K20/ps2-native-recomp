#include "ps2/rollback.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

bool check(bool ok, const char *what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    return ok;
}

}

int main() {
    bool ok = true;

    ps2::rollback::InputPacket packet;
    packet.session = 0x0123456789ABCDEF;
    packet.frame = 0xFEDCBA9876543210;
    packet.input.buttons = 0xA55A;
    packet.input.axes = {0x01, 0x7F, 0x80, 0xFE};
    packet.input.l2 = 0x12;
    packet.input.r2 = 0x34;
    const auto encoded_packet = ps2::rollback::encode_input_packet(packet);
    ps2::rollback::InputPacket decoded_packet;
    ok &= check(ps2::rollback::decode_input_packet(encoded_packet, decoded_packet) && decoded_packet == packet,
                "frame-tagged input packet round-trips");
    auto malformed_packet = encoded_packet;
    malformed_packet[4] = 2;
    ok &= check(!ps2::rollback::decode_input_packet(malformed_packet, decoded_packet) && decoded_packet == packet,
                "unsupported packet version is rejected without changing output");
    malformed_packet = encoded_packet;
    malformed_packet[5] = 0x80;
    ok &= check(!ps2::rollback::decode_input_packet(malformed_packet, decoded_packet),
                "unknown input packet flags are rejected");
    ok &= check(!ps2::rollback::decode_input_packet(std::span(encoded_packet).first(encoded_packet.size() - 1), decoded_packet),
                "truncated input packet is rejected");
    auto empty_session_packet = packet;
    empty_session_packet.session = 0;
    const auto encoded_empty_session = ps2::rollback::encode_input_packet(empty_session_packet);
    ok &= check(!ps2::rollback::decode_input_packet(encoded_empty_session, decoded_packet) && decoded_packet == packet,
                "input packet rejects an empty session without changing output");

    ps2::rollback::StateHashPacket hash_packet{packet.session, packet.frame, 0xA1B2C3D4E5F60718};
    const auto encoded_hash_packet = ps2::rollback::encode_state_hash_packet(hash_packet);
    ps2::rollback::StateHashPacket decoded_hash_packet;
    ok &= check(ps2::rollback::decode_state_hash_packet(encoded_hash_packet, decoded_hash_packet) &&
                    decoded_hash_packet == hash_packet,
                "state-hash packet round-trips");
    auto malformed_hash_packet = encoded_hash_packet;
    malformed_hash_packet[6] = 1;
    ok &= check(!ps2::rollback::decode_state_hash_packet(malformed_hash_packet, decoded_hash_packet) &&
                    decoded_hash_packet == hash_packet,
                "state-hash packet rejects reserved flags without changing output");
    hash_packet.session = 0;
    malformed_hash_packet = ps2::rollback::encode_state_hash_packet(hash_packet);
    ok &= check(!ps2::rollback::decode_state_hash_packet(malformed_hash_packet, decoded_hash_packet),
                "state-hash packet rejects an empty session");

    std::array<ps2::rollback::InputPacket, 3> input_batch{packet, packet, packet};
    input_batch[0].frame = 20;
    input_batch[1].frame = 21;
    input_batch[2].frame = 22;
    input_batch[1].input.buttons = 0x1234;
    const auto encoded_batch = ps2::rollback::encode_input_batch(packet.session, input_batch);
    std::vector<ps2::rollback::InputPacket> decoded_batch;
    ok &= check(ps2::rollback::decode_input_batch(encoded_batch, decoded_batch) &&
                    decoded_batch == std::vector<ps2::rollback::InputPacket>(input_batch.begin(), input_batch.end()),
                "redundant input batch round-trips");
    auto malformed_batch = encoded_batch;
    malformed_batch.back() = 0x80;
    ok &= check(!ps2::rollback::decode_input_batch(malformed_batch, decoded_batch) &&
                    decoded_batch == std::vector<ps2::rollback::InputPacket>(input_batch.begin(), input_batch.end()),
                "invalid batch entry is rejected without changing output");
    input_batch[2].frame = input_batch[1].frame;
    ok &= check(ps2::rollback::encode_input_batch(packet.session, input_batch).empty(),
                "unordered input batch cannot be encoded");

    ps2::rollback::ReplayRange replay;
    ok &= check(replay.begin(10, 14) && replay.active() && replay.end_frame() == 14,
                "replay range spans restored frame to old head");
    ok &= check(!replay.finish_frame(13) && replay.active(), "replay stays active before old head");
    ok &= check(replay.finish_frame(14) && !replay.active(), "replay stops at old head");
    ok &= check(!replay.begin(14, 14) && !replay.active(), "replay is skipped when snapshot is already at head");

    ps2::rollback::RestoreAttemptGate restore_gate;
    ok &= check(restore_gate.should_attempt(20), "restore gate allows the first attempt at a frame head");
    restore_gate.mark_attempt(20);
    ok &= check(!restore_gate.should_attempt(20) && restore_gate.should_attempt(21),
                "restore gate suppresses repeated attempts but permits the next head");
    restore_gate.reset();
    ok &= check(restore_gate.should_attempt(20),
                "new rollback prerequisites allow retrying at the same frame head");
    restore_gate.mark_attempt(UINT64_MAX);
    ok &= check(!restore_gate.should_attempt(UINT64_MAX) && restore_gate.should_attempt(20),
                "restore gate distinguishes the maximum frame from an unset attempt");
    restore_gate.reset();
    ok &= check(restore_gate.should_attempt(UINT64_MAX),
                "reset restore gate permits retry at the maximum frame");

    ps2::rollback::SnapshotRing snapshots(512, 3, 8, 3);
    std::vector<std::uint8_t> state(32);
    for (std::size_t i = 0; i < state.size(); ++i) state[i] = static_cast<std::uint8_t>(i);
    ok &= check(snapshots.capture(10, state), "capture initial full snapshot");
    state[2] ^= 0x55;
    const auto frame11 = state;
    ok &= check(snapshots.capture(11, state), "capture first page delta");
    state[19] ^= 0xAA;
    const auto frame12 = state;
    ok &= check(snapshots.capture(12, state), "capture second page delta");
    state[30] ^= 0x3C;
    const auto frame13 = state;
    ok &= check(snapshots.capture(13, state), "capture and evict oldest snapshot");
    ok &= check(snapshots.size() == 3 && snapshots.oldest_frame() == 11, "frame limit keeps most recent snapshots");
    std::vector<std::uint8_t> restored;
    ok &= check(snapshots.restore(11, restored) && restored == frame11, "restore promoted oldest retained snapshot");
    ok &= check(snapshots.restore(12, restored) && restored == frame12, "restore intermediate delta");
    ok &= check(snapshots.restore(13, restored) && restored == frame13, "restore newest delta");
    std::uint64_t frame_hash = 0, repeated_hash = 0;
    ok &= check(snapshots.hash(12, frame_hash) && snapshots.hash(12, repeated_hash) && frame_hash == repeated_hash,
                "snapshot hash is stable for the same frame");
    ok &= check(snapshots.hash(13, repeated_hash) && frame_hash != repeated_hash,
                "snapshot hash detects a changed machine image");
    ok &= check(!snapshots.hash(99, repeated_hash), "snapshot hash rejects frames outside retained history");
    std::uint64_t restored_frame = UINT64_MAX;
    ok &= check(snapshots.restore_at_or_before(12, restored_frame, restored) && restored_frame == 12 && restored == frame12,
                "select newest snapshot at or before requested frame");
    ok &= check(snapshots.discard_after(12) && snapshots.newest_frame() == 12 && snapshots.restore(12, restored) &&
                    restored == frame12 && !snapshots.restore(13, restored),
                "discard snapshots from abandoned timeline");
    ok &= check(snapshots.hash(12, repeated_hash) && repeated_hash == frame_hash,
                "discarding later snapshots preserves retained frame hashes");
    state = frame12;
    state[30] ^= 0x3C;
    ok &= check(snapshots.capture(13, state) && snapshots.restore(13, restored) && restored == frame13,
                "capture valid replayed frame after timeline discard");
    ok &= check(snapshots.hash(13, repeated_hash) && repeated_hash == ps2::rollback::state_hash(frame13),
                "replayed snapshot receives its own state hash");
    ok &= check(!snapshots.restore(10, restored), "evicted snapshot is unavailable");
    ok &= check(snapshots.bytes_used() <= 512, "snapshot payload respects byte limit");
    ps2::rollback::SnapshotRing too_small(8, 2, 4, 2);
    ok &= check(!too_small.capture(1, state) && too_small.size() == 0, "oversized initial snapshot is rejected");

    struct Input { std::uint8_t buttons = 0; bool operator==(const Input &) const = default; };
    ps2::rollback::InputHistory<Input> inputs(4);
    inputs.set_local(100, {1});
    inputs.set_local(101, {2});
    Input local, remote;
    ok &= check(inputs.inputs_for_simulation(100, local, remote) && local.buttons == 1 && remote.buttons == 0,
                "first frame predicts neutral remote input");
    ok &= check(inputs.receive_remote(100, {7}) && inputs.take_rollback_frame() == 100,
                "late differing input requests rollback at its frame");
    ok &= check(!inputs.pending_rollback_frame(), "taking rollback request clears pending correction");
    inputs.rewind_from(100);
    ok &= check(inputs.inputs_for_simulation(100, local, remote) && remote.buttons == 7,
                "re-simulation uses received remote input");
    ok &= check(inputs.inputs_for_simulation(101, local, remote) && remote.buttons == 7,
                "missing later input predicts the last known remote input");
    ok &= check(inputs.receive_remote(101, {7}) && !inputs.take_rollback_frame(), "matching predicted input needs no rollback");
    ok &= check(inputs.receive_remote(101, {7}), "identical retransmitted remote input is idempotent");
    inputs.set_local(102, {3});
    ok &= check(inputs.inputs_for_simulation(102, local, remote) && remote.buttons == 7,
                "later frame continues predicting last received input");
    ok &= check(inputs.receive_remote(102, {9}) && inputs.take_rollback_frame() == 102,
                "late input correction identifies its changed frame");
    ok &= check(!inputs.receive_remote(102, {8}) && !inputs.take_rollback_frame(),
                "conflicting retransmitted remote input is rejected");
    inputs.set_local(104, {4});
    ok &= check(inputs.oldest_frame() == 101 && inputs.size() == 3, "input history prunes entries outside its frame window");
    ok &= check(!inputs.receive_remote(100, {3}), "late input older than the retained window is rejected");
    ok &= check(!inputs.inputs_for_simulation(100, local, remote), "pruned local input cannot be simulated");

    ps2::rollback::InputHistory<Input> pruned_prediction(3);
    pruned_prediction.set_prediction_seed({4});
    pruned_prediction.set_local(1, {1});
    ok &= check(pruned_prediction.receive_remote(1, {7}), "confirmed input is recorded before eviction");
    pruned_prediction.set_local(2, {1});
    pruned_prediction.set_local(3, {1});
    pruned_prediction.set_local(4, {1});
    ok &= check(pruned_prediction.inputs_for_simulation(4, local, remote) && remote.buttons == 7,
                "prediction retains the last confirmed input after its frame is pruned");
    ok &= check(pruned_prediction.receive_remote(3, {9}) &&
                    pruned_prediction.inputs_for_frame(4, local, remote) && remote.buttons == 9,
                "newer retained confirmed input overrides the pruned prediction");
    ok &= check(pruned_prediction.receive_remote(4, {7}) && !pruned_prediction.pending_rollback_frame(),
                "matching simulated input after pruning does not request rollback");
    pruned_prediction.set_frame_anchor(7);
    pruned_prediction.set_local(7, {1});
    ok &= check(pruned_prediction.inputs_for_frame(7, local, remote) && remote.buttons == 7,
                "prediction advances when a newer confirmed input is pruned");
    pruned_prediction.clear();
    pruned_prediction.set_local(8, {1});
    ok &= check(pruned_prediction.inputs_for_frame(8, local, remote) && remote.buttons == 4,
                "clearing history restores the initial prediction seed");

    ps2::rollback::InputHistory<Input> expiring_correction(2);
    expiring_correction.set_local(1, {1});
    ok &= check(expiring_correction.inputs_for_simulation(1, local, remote) &&
                    expiring_correction.receive_remote(1, {7}) &&
                    expiring_correction.pending_rollback_frame() == 1,
                "late input creates a pending rollback correction");
    expiring_correction.set_frame_anchor(3);
    expiring_correction.set_local(3, {3});
    ok &= check(!expiring_correction.pending_rollback_frame() &&
                    expiring_correction.take_expired_rollback_frame() == 1,
                "correction is reported when its input frame expires from history");
    ok &= check(!expiring_correction.take_expired_rollback_frame(),
                "expired correction notification is consumed once");

    ps2::rollback::InputHistory<Input> retransmitted_inputs(4);
    retransmitted_inputs.set_local(1, {1});
    retransmitted_inputs.inputs_for_simulation(1, local, remote);
    ok &= check(retransmitted_inputs.receive_remote(1, {7}) && retransmitted_inputs.take_rollback_frame() == 1,
                "first late input requests rollback");
    ok &= check(retransmitted_inputs.receive_remote(1, {7}) && !retransmitted_inputs.take_rollback_frame(),
                "identical retransmission does not re-request rollback");
    retransmitted_inputs.set_local(2, {2});
    retransmitted_inputs.inputs_for_simulation(2, local, remote);
    ok &= check(retransmitted_inputs.receive_remote(2, {8}) && retransmitted_inputs.pending_rollback_frame() == 2,
                "pending correction can be inspected without consuming it");
    retransmitted_inputs.acknowledge_rollback_frame(1);
    ok &= check(retransmitted_inputs.pending_rollback_frame() == 2, "stale acknowledgement preserves newer correction");
    retransmitted_inputs.acknowledge_rollback_frame(2);
    ok &= check(!retransmitted_inputs.pending_rollback_frame(), "successful scheduling acknowledges correction");

    ps2::rollback::InputHistory<Input> bounded_inputs(4);
    bounded_inputs.set_frame_anchor(100);
    bounded_inputs.set_local(100000, {1});
    ok &= check(!bounded_inputs.receive_remote(100000, {1}) && bounded_inputs.newest_frame() == 100 &&
                    bounded_inputs.size() == 0,
                "far-future input cannot advance or poison the frame window");
    const std::array<ps2::rollback::InputHistory<Input>::RemoteFrame, 2> far_future_batch{{{101, {1}}, {100000, {2}}}};
    ok &= check(!bounded_inputs.receive_remote_batch(far_future_batch) && bounded_inputs.size() == 0,
                "far-future batch is rejected atomically");
    ps2::rollback::InputHistory<Input> replay_inputs(4);
    replay_inputs.set_frame_anchor(10);
    replay_inputs.set_local(11, {1});
    replay_inputs.set_local(12, {2});
    ok &= check(replay_inputs.has_local_range(11, 12), "replay accepts a contiguous recorded local-input range");
    ok &= check(!replay_inputs.has_local_range(11, 13), "replay rejects local-input ranges with missing frames");
    ok &= check(!replay_inputs.has_local_range(10, 14), "replay rejects ranges wider than the retained input window");

    ps2::rollback::InputHistory<Input> batched_inputs(4);
    batched_inputs.set_local(1, {1});
    ok &= check(batched_inputs.inputs_for_simulation(1, local, remote), "batch test frame predicts remote input");
    const std::array<ps2::rollback::InputHistory<Input>::RemoteFrame, 2> remote_batch{{{1, {7}}, {2, {8}}}};
    ok &= check(batched_inputs.receive_remote_batch(remote_batch) && batched_inputs.take_rollback_frame() == 1,
                "remote input batch applies and reports earliest correction");
    batched_inputs.set_local(3, {3});
    const std::array<ps2::rollback::InputHistory<Input>::RemoteFrame, 2> invalid_remote_batch{{{3, {9}}, {2, {8}}}};
    ok &= check(!batched_inputs.receive_remote_batch(invalid_remote_batch) && batched_inputs.size() == 3,
                "invalid input batch is rejected atomically");
    const std::array<ps2::rollback::InputHistory<Input>::RemoteFrame, 2> conflicting_remote_batch{{{2, {6}}, {3, {9}}}};
    ok &= check(!batched_inputs.receive_remote_batch(conflicting_remote_batch) && batched_inputs.size() == 3 &&
                    batched_inputs.inputs_for_frame(3, local, remote) && remote.buttons == 8,
                "batch conflicting with received input is rejected atomically");

    ps2::rollback::InputHistory<Input> peer_a(8), peer_b(8);
    peer_a.set_prediction_seed({0});
    peer_b.set_prediction_seed({0});
    for (std::uint64_t frame = 1; frame <= 2; ++frame) {
        peer_a.set_local(frame, {static_cast<std::uint8_t>(frame)});
        peer_b.set_local(frame, {static_cast<std::uint8_t>(frame + 6)});
        ok &= check(peer_a.inputs_for_simulation(frame, local, remote) && remote.buttons == 0 &&
                        peer_b.inputs_for_simulation(frame, local, remote) && remote.buttons == 0,
                    "peers simulate with predicted neutral input while initial packets are delayed");
    }

    std::array<ps2::rollback::InputPacket, 2> peer_a_batch{}, peer_b_batch{};
    for (std::size_t i = 0; i < peer_a_batch.size(); ++i) {
        peer_a_batch[i].session = peer_b_batch[i].session = 0x99887766;
        peer_a_batch[i].frame = peer_b_batch[i].frame = i + 1;
        peer_a_batch[i].input.buttons = static_cast<std::uint16_t>(i + 1);
        peer_b_batch[i].input.buttons = static_cast<std::uint16_t>(i + 7);
    }
    const auto peer_a_wire = ps2::rollback::encode_input_batch(0x99887766, peer_a_batch);
    const auto peer_b_wire = ps2::rollback::encode_input_batch(0x99887766, peer_b_batch);
    std::vector<ps2::rollback::InputPacket> peer_a_decoded, peer_b_decoded;
    const bool peer_batches_decoded = ps2::rollback::decode_input_batch(peer_a_wire, peer_a_decoded) &&
                                      ps2::rollback::decode_input_batch(peer_b_wire, peer_b_decoded);
    ok &= check(peer_batches_decoded, "peers decode redundant batches after a delayed initial packet");
    std::array<ps2::rollback::InputHistory<Input>::RemoteFrame, 2> peer_a_remote{}, peer_b_remote{};
    if (peer_batches_decoded) {
        for (std::size_t i = 0; i < peer_a_remote.size(); ++i) {
            peer_a_remote[i] = {peer_b_decoded[i].frame, {static_cast<std::uint8_t>(peer_b_decoded[i].input.buttons)}};
            peer_b_remote[i] = {peer_a_decoded[i].frame, {static_cast<std::uint8_t>(peer_a_decoded[i].input.buttons)}};
        }
    }
    ok &= check(peer_batches_decoded && peer_a.receive_remote_batch(peer_a_remote) &&
                    peer_b.receive_remote_batch(peer_b_remote) && peer_a.take_rollback_frame() == 1 &&
                    peer_b.take_rollback_frame() == 1,
                "late redundant batches request rollback from the earliest corrected frame");
    peer_a.rewind_from(1);
    peer_b.rewind_from(1);
    bool peers_resimulated = true;
    for (std::uint64_t frame = 1; frame <= 2; ++frame) {
        peers_resimulated &= peer_a.inputs_for_simulation(frame, local, remote) &&
                             local.buttons == frame && remote.buttons == frame + 6;
        peers_resimulated &= peer_b.inputs_for_simulation(frame, local, remote) &&
                             local.buttons == frame + 6 && remote.buttons == frame;
    }
    ok &= check(peers_resimulated, "both peers replay matching local and corrected remote inputs");
    ok &= check(peer_a.receive_remote_batch(peer_a_remote) && peer_b.receive_remote_batch(peer_b_remote) &&
                    !peer_a.take_rollback_frame() && !peer_b.take_rollback_frame(),
                "duplicate peer batches are idempotent after replay");

    ps2::rollback::SnapshotRing peer_a_states(256, 4, 8, 2), peer_b_states(256, 4, 8, 2);
    std::vector<std::uint8_t> peer_a_state{1, 2, 3, 4}, peer_b_state = peer_a_state;
    ok &= check(peer_a_states.capture(1, peer_a_state) && peer_b_states.capture(1, peer_b_state),
                "peers retain their first post-replay state");
    std::uint64_t peer_a_hash = 0, peer_b_hash = 0;
    ok &= check(peer_a_states.hash(1, peer_a_hash) && peer_b_states.hash(1, peer_b_hash) &&
                    peer_a_hash == peer_b_hash,
                "matching peer states produce matching frame hashes");
    const auto peer_a_hash_wire = ps2::rollback::encode_state_hash_packet({0x99887766, 1, peer_a_hash});
    ps2::rollback::StateHashPacket peer_b_hash_packet;
    ok &= check(ps2::rollback::decode_state_hash_packet(peer_a_hash_wire, peer_b_hash_packet) &&
                    peer_b_hash_packet.session == 0x99887766 && peer_b_hash_packet.frame == 1 &&
                    peer_b_hash_packet.hash == peer_b_hash,
                "peer exchanges and verifies matching state-hash packet");
    peer_a_state[2] ^= 0x80;
    ok &= check(peer_a_states.capture(2, peer_a_state) && peer_b_states.capture(2, peer_b_state) &&
                    peer_a_states.hash(2, peer_a_hash) && peer_b_states.hash(2, peer_b_hash) &&
                    peer_a_hash != peer_b_hash,
                "peer state divergence is detectable at its frame");
    const auto divergent_hash_wire = ps2::rollback::encode_state_hash_packet({0x99887766, 2, peer_a_hash});
    ok &= check(ps2::rollback::decode_state_hash_packet(divergent_hash_wire, peer_b_hash_packet) &&
                    peer_b_hash_packet.frame == 2 && peer_b_hash_packet.hash != peer_b_hash,
                "peer hash exchange reports divergence at the matching frame");
    ok &= check(peer_a_states.hash(1, peer_a_hash) && peer_b_states.hash(1, peer_b_hash) &&
                    peer_a_hash == peer_b_hash,
                "later divergence does not alter earlier frame hashes");

    return ok ? 0 : 1;
}
