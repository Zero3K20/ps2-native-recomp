#include "../runtime/src/gs/gpu/upload_cache_policy.hpp"

#include <cstdio>

int main() {
    using ps2::gs::gpu::detail::UploadCacheDescriptor;
    using ps2::gs::gpu::detail::UploadCachePolicy;

    UploadCachePolicy policy;
    const UploadCacheDescriptor video{1, 2, 3, 4, 5, 640, 640 * 448, 0, 640 * 448, 0, 640 * 448 * 4};
    if (!policy.should_hash(video) || !policy.observe(video, 11) || !policy.should_hash(video) || policy.observe(video, 12) ||
        policy.should_hash(video) || policy.observe(video, 13)) {
        std::puts("FAIL: changing uploads were not bypassed after their content changed");
        return 1;
    }

    policy.clear();
    const UploadCacheDescriptor static_texture{1, 2, 3, 4, 5, 128, 128 * 64, 0, 128 * 64, 0, 128 * 64 * 4};
    if (!policy.should_hash(static_texture) || !policy.observe(static_texture, 21) || !policy.should_hash(static_texture) ||
        !policy.observe(static_texture, 21) || !policy.should_hash(static_texture) || !policy.observe(static_texture, 21)) {
        std::puts("FAIL: identical uploads were incorrectly bypassed");
        return 1;
    }

    const UploadCacheDescriptor other_destination{9, 2, 3, 4, 5, 128, 128 * 64, 0, 128 * 64, 0, 128 * 64 * 4};
    if (!policy.should_hash(other_destination) || !policy.observe(other_destination, 22) || !policy.should_hash(other_destination)) {
        std::puts("FAIL: upload history leaked across destinations");
        return 1;
    }

    std::puts("ok: changing upload destinations are bypassed without affecting stable uploads");
    return 0;
}
