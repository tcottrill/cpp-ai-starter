#pragma once
// ===========================================================================
// win32_args.h - the process command line as UTF-8 argc/argv.
//
// A wWinMain program gets no narrow argv from the CRT (only __wargv is
// populated). Call this once and pass the result to portable code.
// ===========================================================================

// argv[argc] is null. The storage is static: valid for the life of the process.
void Win32_BuildUtf8Args(int& argc, char**& argv);
