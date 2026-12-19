#include "ps2/system.hpp"

#include <array>
#include <cstdio>

namespace {

bool check(bool condition, const char *what) {
    std::printf("%s %s\n", condition ? "PASS" : "FAIL", what);
    return condition;
}

int audio_flushes = 0;

}

int main() {
    bool ok = true;
    ps2::set_rollback_audio_flush([] { ++audio_flushes; });
    ps2::set_rollback_replaying(true);
    ok &= check(ps2::rollback_replaying() && audio_flushes == 1, "replay mode flushes queued host audio once");
    ps2::set_rollback_replaying(true);
    ok &= check(audio_flushes == 1, "re-entering replay mode does not repeatedly flush audio");
    ps2::set_rollback_replaying(false);
    ok &= check(!ps2::rollback_replaying(), "replay side-effect suppression can be disabled");

    ps2::set_rollback_session_active(true);
    ok &= check(ps2::rollback_session_active(), "rollback session mode can be enabled");
    ps2::set_rollback_session_active(false);
    ok &= check(!ps2::rollback_session_active(), "rollback session mode can be disabled");
    ok &= check(!ps2::request_rollback_snapshot(false, nullptr, nullptr), "snapshot requests reject missing state storage");

    ok &= check(ps2::rollback_enable_input_history(4), "runtime accepts a bounded input-history window");
    ok &= check(ps2::rollback_set_network_session(0x12345678), "runtime configures a network session identifier");
    ok &= check(ps2::rollback_enable_snapshot_history(1024 * 1024, 4), "runtime enables bounded automatic snapshot history");
    std::uint64_t oldest_snapshot = 0, newest_snapshot = 0;
    ok &= check(!ps2::rollback_snapshot_window(oldest_snapshot, newest_snapshot),
                "snapshot window remains empty until an emulation safe point");
    std::uint64_t state_hash = 0;
    bool hashes_match = true;
    ok &= check(!ps2::rollback_snapshot_hash(0, state_hash) &&
                    !ps2::rollback_compare_snapshot_hash(0, state_hash, hashes_match),
                "runtime hash comparison rejects frames without retained snapshots");
    std::vector<std::uint8_t> hash_packet{0xAA};
    ok &= check(!ps2::rollback_make_state_hash_packet(0, hash_packet) && hash_packet == std::vector<std::uint8_t>{0xAA},
                "runtime hash packet generation failure preserves output");
    ps2::rollback::StateHashPacket remote_hash{0x12345678, 0, state_hash};
    const auto encoded_remote_hash = ps2::rollback::encode_state_hash_packet(remote_hash);
    hashes_match = false;
    ok &= check(!ps2::rollback_receive_state_hash_packet(encoded_remote_hash, hashes_match) && !hashes_match,
                "runtime hash packet comparison failure preserves output");
    remote_hash.session++;
    const auto wrong_session_hash = ps2::rollback::encode_state_hash_packet(remote_hash);
    hashes_match = false;
    ok &= check(!ps2::rollback_receive_state_hash_packet(wrong_session_hash, hashes_match) && !hashes_match,
                "runtime rejects state hashes from another session without changing output");
    ps2::RollbackSnapshot restore_storage;
    ok &= check(!ps2::rollback_request_restore_for_input(0, &restore_storage, nullptr),
                "rollback restore rejects missing snapshot history");
    ps2::set_pad_buttons(3);
    ps2::latch_pads_now();
    ps2::RollbackInput local, remote;
    ok &= check(ps2::rollback_inputs_for_frame(0, local, remote) && local.buttons == 3 && remote.buttons == 0 &&
                    remote.connected,
                "frame latch records local input and predicts a connected neutral remote pad");
    std::vector<std::uint8_t> local_batch;
    ok &= check(ps2::rollback_make_local_input_batch(0, 1, local_batch),
                "runtime creates redundant local input packet");
    std::vector<ps2::rollback::InputPacket> decoded_local_batch;
    ok &= check(ps2::rollback::decode_input_batch(local_batch, decoded_local_batch) && decoded_local_batch.size() == 1 &&
                    decoded_local_batch[0].session == 0x12345678 && decoded_local_batch[0].frame == 0 &&
                    decoded_local_batch[0].input.buttons == 3,
                "local packet carries session, frame and latched input");
    ok &= check(!ps2::rollback_make_local_input_batch(1, 2, local_batch),
                "local packet generation rejects missing frame history");
    ps2::RollbackInput received;
    received.buttons = 5;
    ok &= check(ps2::rollback_submit_remote_input(0, received), "runtime accepts frame-tagged remote input");
    std::uint64_t rollback_frame = UINT64_MAX;
    ok &= check(ps2::rollback_take_requested_frame(rollback_frame) && rollback_frame == 0,
                "runtime exposes the frame that needs rollback");
    ok &= check(ps2::rollback_inputs_for_frame(0, local, remote) && remote.buttons == 5,
                "runtime frame history returns the corrected remote input");
    ps2::set_rollback_replaying(true);
    ps2::set_pad_buttons(11);
    ps2::latch_pads_now();
    ok &= check(ps2::rollback_inputs_for_frame(0, local, remote) && local.buttons == 3 && remote.buttons == 5,
                "replay reuses recorded local input instead of sampling changed host input");
    ps2::set_rollback_replaying(false);
    ps2::rollback::InputPacket packet;
    packet.session = 0x12345678;
    packet.frame = 0;
    packet.input.buttons = 5;
    const auto encoded_packet = ps2::rollback::encode_input_packet(packet);
    ok &= check(ps2::rollback_receive_remote_packet(encoded_packet), "runtime accepts matching-session remote packet");
    packet.frame = UINT64_MAX;
    const auto future_packet = ps2::rollback::encode_input_packet(packet);
    ok &= check(!ps2::rollback_receive_remote_packet(future_packet), "runtime rejects packets beyond its frame window");
    packet.frame = 0;
    packet.session++;
    const auto wrong_session = ps2::rollback::encode_input_packet(packet);
    ok &= check(!ps2::rollback_receive_remote_packet(wrong_session), "runtime rejects packets from another session");
    auto malformed_packet = encoded_packet;
    malformed_packet[4] = 0;
    ok &= check(!ps2::rollback_receive_remote_packet(malformed_packet), "runtime rejects malformed remote packet");
    std::array<ps2::rollback::InputPacket, 2> packet_batch{};
    packet_batch[0].session = 0x12345678;
    packet_batch[0].frame = 0;
    packet_batch[0].input.buttons = 5;
    packet_batch[1] = packet_batch[0];
    packet_batch[1].frame = 1;
    packet_batch[1].input.buttons = 9;
    const auto encoded_batch = ps2::rollback::encode_input_batch(0x12345678, packet_batch);
    ok &= check(ps2::rollback_receive_remote_batch(encoded_batch), "runtime accepts matching-session redundant input batch");
    ok &= check(!ps2::rollback_take_requested_frame(rollback_frame),
                "retransmitted matching input does not schedule another rollback");
    ok &= check(ps2::rollback_inputs_for_frame(0, local, remote) && remote.buttons == 5,
                "redundant input batch preserves the existing frame input");
    packet_batch[0].session++;
    const auto wrong_session_batch = ps2::rollback::encode_input_batch(packet_batch[0].session, packet_batch);
    ok &= check(!ps2::rollback_receive_remote_batch(wrong_session_batch), "runtime rejects a batch from another session");
    ps2::rollback_disable_input_history();
    ok &= check(!ps2::rollback_submit_remote_input(0, received), "disabled runtime history rejects remote input");
    ok &= check(!ps2::rollback_receive_remote_packet(encoded_packet), "disabled runtime history rejects remote packets");
    rollback_frame = UINT64_MAX;
    ok &= check(!ps2::rollback_take_expired_frame(rollback_frame) && rollback_frame == UINT64_MAX,
                "disabled runtime history has no expired correction and preserves output");
    ok &= check(!ps2::rollback_snapshot_window(oldest_snapshot, newest_snapshot),
                "disabling rollback session releases automatic snapshot history");
    return ok ? 0 : 1;
}
