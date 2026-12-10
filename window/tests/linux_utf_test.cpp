// Unit tests for Utf8ToUtf16Units.
#include "linux_keys.h"
#include <cstdio>

static int g_failures = 0;

static void Check(bool ok, const char* name)
{
	std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok) ++g_failures;
}

int main()
{
	uint32_t u[8] = {};
	{
		const int n = Utf8ToUtf16Units("a", u, 8);
		Check(n == 1 && u[0] == 0x61, "Utf_Ascii");
	}
	{
		const int n = Utf8ToUtf16Units("\xC3\xA9", u, 8);
		Check(n == 1 && u[0] == 0xE9, "Utf_TwoByte");
	}
	{
		const int n = Utf8ToUtf16Units("\xE2\x82\xAC", u, 8);
		Check(n == 1 && u[0] == 0x20AC, "Utf_ThreeByte");
	}
	{
		const int n = Utf8ToUtf16Units("\xF0\x9F\x98\x80", u, 8);
		Check(n == 2 && u[0] == 0xD83D && u[1] == 0xDE00, "Utf_SurrogatePair");
	}
	Check(Utf8ToUtf16Units("\t", u, 8) == 0, "Utf_TabSkipped");
	Check(Utf8ToUtf16Units("\x7f", u, 8) == 0, "Utf_DelSkipped");
	Check(Utf8ToUtf16Units("\r\n", u, 8) == 0, "Utf_NewlinesSkipped");
	{
		const int n = Utf8ToUtf16Units("ab", u, 1);
		Check(n == 1 && u[0] == 0x61, "Utf_MaxUnitsRespected");
	}
	{
		// A surrogate pair that does not fit is not split.
		const int n = Utf8ToUtf16Units("a\xF0\x9F\x98\x80", u, 2);
		Check(n == 1 && u[0] == 0x61, "Utf_PairNotSplit");
	}
	{
		const int n = Utf8ToUtf16Units("\xC3", u, 8);
		Check(n == 0, "Utf_TruncatedSequenceSkipped");
	}
	Check(Utf8ToUtf16Units(nullptr, u, 8) == 0, "Utf_NullInput");
	Check(Utf8ToUtf16Units("a", u, 0) == 0, "Utf_ZeroMax");

	std::printf("%d failure(s)\n", g_failures);
	return g_failures;
}
