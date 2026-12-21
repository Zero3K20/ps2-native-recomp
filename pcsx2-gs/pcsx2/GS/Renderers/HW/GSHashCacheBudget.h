#pragma once

// ps2-native-recomp: byte limit for unused hash-cache textures.
#include <cstddef>
#include <cstdint>

namespace GSHashCacheBudget
{
inline constexpr std::size_t MAX_ENTRIES = 800;
inline constexpr std::uint64_t MAX_BYTES = 512ull * 1024 * 1024;

inline constexpr bool IsOverBudget(std::size_t entries, std::uint64_t bytes)
{
	return entries > MAX_ENTRIES || bytes > MAX_BYTES;
}
} // namespace GSHashCacheBudget
