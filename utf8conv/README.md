# utf8conv

A single header (`utf8conv.h`) for UTF-8 / UTF-16 / UTF-32 / wide-string
conversion in C++17. Standard library only: no `<windows.h>`, no `<codecvt>`,
no `<locale>`, no exceptions from the conversion itself. It replaces a
third-party Windows-only header.

## API (namespace `utf8conv`)

```cpp
bool           IsValidUtf8(std::string_view);      // strictly well-formed UTF-8?
std::u16string Utf8ToUtf16(std::string_view);
std::string    Utf16ToUtf8(std::u16string_view);
std::u32string Utf8ToUtf32(std::string_view);
std::string    Utf32ToUtf8(std::u32string_view);
std::wstring   Utf8ToWide(std::string_view);       // UTF-16 where wchar_t is 16 bits (Windows), UTF-32 where it is 32 bits (Linux)
std::string    WideToUtf8(std::wstring_view);
```

All take `string_view` types, so a `std::string`, `std::wstring` or literal
converts implicitly. Never pass a null `const char*`. Embedded NULs are kept;
empty input gives empty output.

## Invalid input

Decoding is strict per the Unicode standard: overlong forms, surrogates encoded
in UTF-8, values above U+10FFFF, truncated sequences and stray continuation
bytes are all invalid. Nothing throws and nothing is dropped silently: each
maximal invalid subpart becomes one U+FFFD (the Unicode-recommended practice,
same as browsers). Examples: `"a\xFFb"` gives a, U+FFFD, b; a truncated 3-byte
lead at the end gives one U+FFFD. Unpaired UTF-16 surrogates and UTF-32
surrogates or values above U+10FFFF also become U+FFFD.

## Windows usage

```cpp
#include "utf8conv.h"
HANDLE h = CreateFileW(utf8conv::Utf8ToWide(utf8Path).c_str(), GENERIC_READ, FILE_SHARE_READ,
                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
wchar_t buf[MAX_PATH];
DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
std::string exePath = utf8conv::WideToUtf8(std::wstring_view(buf, n));
```

## Tests

`tests\build_and_run.bat [c++17|c++20]` builds `tests\build\utf8conv_tests.exe`
with MSVC (`/W4`) and runs it; the exit code is nonzero if any check fails. On
Linux: `g++ -std=c++17 -Wall -Wextra -Wconversion -I. tests/utf8conv_tests.cpp -o /tmp/t && /tmp/t`.

## Vendoring

Programs vendor a copy of `utf8conv.h` and must keep it in sync with this master
copy in `shared\utf8conv`.
