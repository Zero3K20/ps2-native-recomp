// Part of ps2-native-recomp, GPL-3.0-or-later.
// No graphics card: the PCSX2 hash-cache streaming and memory limits.
//     ninja ps2pcsx2preloadtest; ps2pcsx2preloadtest
#include "GS/Renderers/HW/GSTextureCache.h"

#include <cstdio>
#include <limits>

struct TestCache : GSTextureCache {
    using GSTextureCache::HashCacheActivity;
    using GSTextureCache::FitsHashCacheBudget;
    using GSTextureCache::HASH_CACHE_BUDGET;
};

int main() {
    int failed = 0;
    auto check = [&](const char *name, bool ok) {
        std::printf("%s %s\n", ok ? "ok  " : "BAD ", name);
        failed += !ok;
    };

    TestCache::HashCacheActivity stream;
    check("first version is cached", !stream.RecordMiss(10));
    check("same frame counts once", !stream.RecordMiss(10));
    check("second frame is cached", !stream.RecordMiss(11));
    check("third frame streams", stream.RecordMiss(12));
    check("streaming detected after three versions", stream.IsStreaming());
    check("continued stream", stream.RecordMiss(13));
    check("quiet period resets streaming", !stream.RecordMiss(16));
    stream.RecordHit();
    check("cache hit clears streaming state", !stream.IsStreaming());
    check("hit resets streaming", !stream.RecordMiss(17));

    TestCache::HashCacheActivity wrap;
    check("first frame before wrap", !wrap.RecordMiss(std::numeric_limits<u32>::max() - 1));
    check("second frame before wrap", !wrap.RecordMiss(std::numeric_limits<u32>::max()));
    check("stream across frame wrap", wrap.RecordMiss(0));

    const u64 budget = TestCache::HASH_CACHE_BUDGET;
    check("allocation within budget", TestCache::FitsHashCacheBudget(budget - 16, 16));
    check("allocation over budget", !TestCache::FitsHashCacheBudget(budget - 16, 17));
    check("already over budget", !TestCache::FitsHashCacheBudget(budget + 1, 0));
    check("oversized allocation", !TestCache::FitsHashCacheBudget(1, std::numeric_limits<u64>::max()));
    return failed != 0;
}
