// SPDX-License-Identifier: MIT
// hello_main_win32.cpp - the Windows entry point: the command line as UTF-8.
#include "hello_app.h"
#include "win32/win32_args.h"

int main()
{
    int argc = 0;
    char** argv = nullptr;
    Win32_BuildUtf8Args(argc, argv);
    return HelloAppMain(argc, argv);
}
