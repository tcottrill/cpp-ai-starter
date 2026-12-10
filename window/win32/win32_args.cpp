#include "win32_args.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>

#pragma comment(lib, "shell32.lib")

static std::string WideToUtf8(const wchar_t* wide)
{
	if (!wide || !*wide)
		return std::string();
	const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
	if (bytes <= 1)
		return std::string();
	std::string out(static_cast<size_t>(bytes - 1), '\0');
	WideCharToMultiByte(CP_UTF8, 0, wide, -1, &out[0], bytes, nullptr, nullptr);
	return out;
}

void Win32_BuildUtf8Args(int& argc, char**& argv)
{
	static std::vector<std::string> s_args;
	static std::vector<char*> s_pointers;
	s_args.clear();
	s_pointers.clear();

	int wideCount = 0;
	LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &wideCount);
	if (wide) {
		s_args.reserve(static_cast<size_t>(wideCount));
		for (int i = 0; i < wideCount; ++i)
			s_args.push_back(WideToUtf8(wide[i]));
		LocalFree(wide);
	}

	s_pointers.reserve(s_args.size() + 1);
	for (std::string& s : s_args)
		s_pointers.push_back(&s[0]);
	s_pointers.push_back(nullptr);

	argc = static_cast<int>(s_args.size());
	argv = s_pointers.data();
}
