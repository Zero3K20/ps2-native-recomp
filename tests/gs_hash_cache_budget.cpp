#include "GSHashCacheBudget.h"

#include <cstdio>

namespace {

int g_failed = 0;

void check(bool ok, const char* what)
{
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		++g_failed;
}

} // namespace

int main()
{
	check(!GSHashCacheBudget::IsOverBudget(800, GSHashCacheBudget::MAX_BYTES), "exact cache limits are allowed");
	check(GSHashCacheBudget::IsOverBudget(801, 0), "entry limit triggers eviction");
	check(GSHashCacheBudget::IsOverBudget(1, GSHashCacheBudget::MAX_BYTES + 1), "byte limit triggers eviction");
	std::printf("%s\n", g_failed ? "FAILED" : "all passed");
	return g_failed ? 1 : 0;
}
