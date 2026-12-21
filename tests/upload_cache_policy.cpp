// The classic renderer's repeated-upload cache decision, no game or GPU needed: ninja ps2uploadcachetest
#include "gs/gpu/upload_cache_policy.hpp"

#include <cstdio>

namespace {

int g_failed = 0;

void check(bool ok, const char *what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

ps2::gs::gpu::detail::UploadCacheDescriptor descriptor(std::uint32_t dbp = 1) {
    return {dbp, 4, 0, 0, 0, 512, 512 * 256, 0, 512 * 256, 0, 512 * 256 * 4};
}

}  // namespace

int main() {
    ps2::gs::gpu::detail::UploadCachePolicy policy;
    const auto video = descriptor();
    check(policy.should_hash(video), "first matching upload descriptor is hashed");
    check(policy.observe(video, 10), "first content for a descriptor remains cacheable");
    check(policy.should_hash(video), "a stable upload is checked for repeats");
    check(policy.observe(video, 10), "repeated stable content remains cacheable");
    check(!policy.observe(video, 11), "changed content marks a descriptor as dynamic");
    check(!policy.should_hash(video), "dynamic uploads skip future content hashing");
    const auto other = descriptor(2);
    check(policy.should_hash(other) && policy.observe(other, 11), "a different upload descriptor has independent history");
    policy.clear();
    check(policy.should_hash(video), "clearing the policy resets dynamic-upload history");
    std::printf("%s\n", g_failed ? "FAILED" : "all passed");
    return g_failed ? 1 : 0;
}
