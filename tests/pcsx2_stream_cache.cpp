// Part of ps2-native-recomp, GPL-3.0-or-later.
// ninja ps2pcsx2streamcachetest; ./ps2pcsx2streamcachetest
#include "GS/Renderers/HW/GSTextureCache.h"

#include <cstdio>

struct TestCache : GSTextureCache
{
	using GSTextureCache::HashCacheActivity;
};

GIFRegTEX0 texture(u32 bp, u32 psm = 0, u32 tw = 10, u32 th = 10)
{
	GIFRegTEX0 tex0 = {};
	tex0.TBP0 = bp;
	tex0.TBW = 10;
	tex0.PSM = psm;
	tex0.TW = tw;
	tex0.TH = th;
	return tex0;
}

int main()
{
	int failed = 0;
	const auto check = [&](const char* name, bool ok) {
		std::printf("%s %s\n", ok ? "ok  " : "BAD ", name);
		failed += !ok;
	};

	TestCache::HashCacheActivity activity;
	const GIFRegTEX0 video = texture(0x2cc0);
	check("first content is cacheable", !activity.RecordMiss(10, video, 0, 1));
	check("same content does not look like a stream", !activity.RecordMiss(10, video, 0, 1));
	check("repeated cache hit does not affect miss history", !activity.IsStreaming(11, video, 0));
	check("second distinct content remains cacheable", !activity.RecordMiss(11, video, 0, 2));
	check("third distinct content marks a stream", activity.RecordMiss(12, video, 0, 3));
	check("stream remains active while looked up", activity.IsStreaming(12, video, 0));
	activity.RecordUse(20, video, 0);
	check("active use extends stream detection", activity.IsStreaming(40, video, 0));
	check("unused stream expires", !activity.IsStreaming(51, video, 0));
	check("quiet period resets detection", !activity.RecordMiss(52, video, 0, 4));
	check("frame counter reset restarts detection", !activity.RecordMiss(1, video, 0, 5));

	TestCache::HashCacheActivity identity;
	check("first source layout", !identity.RecordMiss(10, video, 0, 1));
	check("different PSM starts new history", !identity.RecordMiss(11, texture(0x2cc0, 1), 0, 2));
	check("different region starts new history", !identity.RecordMiss(12, texture(0x2cc0, 1), 4, 3));
	check("layout change cannot inherit streaming state", !identity.IsStreaming(12, video, 0));

	TestCache::HashCacheActivity same_frame;
	check("first same-frame version", !same_frame.RecordMiss(100, video, 0, 1));
	check("second same-frame version", !same_frame.RecordMiss(100, video, 0, 2));
	check("third same-frame version detected", same_frame.RecordMiss(100, video, 0, 3));

	return failed ? 1 : 0;
}
