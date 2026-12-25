// Part of ps2-native-recomp, GPL-3.0-or-later.
// ninja ps2pcsx2streamcachetest; ./ps2pcsx2streamcachetest
#include "GS/Renderers/HW/GSTextureCache.h"

#include <cstdio>

struct TestCache : GSTextureCache
{
	using GSTextureCache::HashCacheActivity;
};

int main()
{
	int failed = 0;
	const auto check = [&](const char* name, bool ok) {
		std::printf("%s %s\n", ok ? "ok  " : "BAD ", name);
		failed += !ok;
	};

	TestCache::HashCacheActivity activity;
	check("first content is cacheable", !activity.RecordMiss(10, 1));
	check("same content does not look like a stream", !activity.RecordMiss(10, 1));
	check("repeated cache hit does not affect miss history", !activity.IsStreaming(11));
	check("second distinct content remains cacheable", !activity.RecordMiss(11, 2));
	check("third distinct content marks a stream", activity.RecordMiss(12, 3));
	check("stream remains active while looked up", activity.IsStreaming(12));
	activity.RecordUse(20);
	check("active use extends stream detection", activity.IsStreaming(40));
	check("unused stream expires", !activity.IsStreaming(51));
	check("quiet period resets detection", !activity.RecordMiss(52, 4));
	check("frame counter reset restarts detection", !activity.RecordMiss(1, 5));

	TestCache::HashCacheActivity same_frame;
	check("first same-frame version", !same_frame.RecordMiss(100, 1));
	check("second same-frame version", !same_frame.RecordMiss(100, 2));
	check("third same-frame version detected", same_frame.RecordMiss(100, 3));

	return failed ? 1 : 0;
}
