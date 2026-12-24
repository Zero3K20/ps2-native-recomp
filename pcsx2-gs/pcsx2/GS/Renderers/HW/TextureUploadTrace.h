// Part of ps2-native-recomp, GPL-3.0-or-later.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace texture_upload_trace {

inline bool enabled()
{
	static const bool on = [] {
		const char* value = std::getenv("PS2_GS_UPLOAD_LOG");
		return value && *value && std::strcmp(value, "0") != 0;
	}();
	return on;
}

// Hash only the meaningful bytes, not the backend's row padding.
inline std::uint64_t checksum(const void* data, std::size_t pitch, std::size_t row_bytes, std::size_t rows)
{
	const auto* bytes = static_cast<const std::uint8_t*>(data);
	std::uint64_t hash = 14695981039346656037ull;
	for (std::size_t y = 0; y < rows; ++y)
	{
		const auto* row = bytes + y * pitch;
		for (std::size_t x = 0; x < row_bytes; ++x)
			hash = (hash ^ row[x]) * 1099511628211ull;
	}
	return hash;
}

struct Log
{
	std::FILE* file;
	std::size_t remaining;

	bool take()
	{
		if (!remaining)
			return false;
		--remaining;
		return true;
	}

	void finish()
	{
		if (!remaining)
			std::fprintf(file, "[gs-upload] log limit reached; further records omitted\n");
	}

	void upload(int frame, const char* path, unsigned bp, unsigned psm, unsigned bw,
		int layer, int x, int y, int width, int height, unsigned bytes_per_pixel, std::uint64_t hash, bool ok)
	{
		if (!take())
			return;
		std::fprintf(file, "[gs-upload] frame=%d path=%s bp=%04X psm=%02X bw=%u layer=%d rect=%d,%d,%d,%d bpp=%u hash=%016llX ok=%d\n",
			frame, path, bp, psm, bw, layer, x, y, width, height, bytes_per_pixel,
			static_cast<unsigned long long>(hash), ok ? 1 : 0);
		finish();
	}

	void decision(int frame, const char* kind, unsigned bp, unsigned psm, unsigned bw, int layer, std::uint64_t hash, bool hit, std::uint64_t clut = 0)
	{
		if (!take())
			return;
		std::fprintf(file, "[gs-upload] frame=%d path=%s bp=%04X psm=%02X bw=%u layer=%d hash=%016llX clut=%016llX result=%s\n",
			frame, kind, bp, psm, bw, layer, static_cast<unsigned long long>(hash), static_cast<unsigned long long>(clut), hit ? "hit" : "miss");
		finish();
	}
};

inline Log& log()
{
	static Log trace{stderr, 20000};
	return trace;
}

inline int start_frame(const char* value)
{
	int frame = 0;
	if (!value || !*value)
		return 0;
	for (; *value; ++value)
	{
		if (*value < '0' || *value > '9' || frame > (std::numeric_limits<int>::max() - (*value - '0')) / 10)
			return 0;
		frame = frame * 10 + (*value - '0');
	}
	return frame;
}

inline bool active(int frame)
{
	if (!enabled())
		return false;
	static const int start = start_frame(std::getenv("PS2_GS_UPLOAD_FROM"));
	return frame >= start && log().remaining != 0;
}

} // namespace texture_upload_trace
