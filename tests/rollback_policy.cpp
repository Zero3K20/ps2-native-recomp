#include "ps2/system.hpp"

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
    return ok ? 0 : 1;
}
