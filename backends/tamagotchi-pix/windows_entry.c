/* SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <wchar.h>

enum { PathCapacity = 32768 };

int wmain(void)
{
    static wchar_t directory[PathCapacity];
    static wchar_t python[PathCapacity];
    static wchar_t command[PathCapacity];
    DWORD length = GetModuleFileNameW(NULL, directory, PathCapacity);
    wchar_t *separator = wcsrchr(directory, L'\\');
    if (!length || length >= PathCapacity || separator == NULL)
        return 2;
    *separator = L'\0';

    const wchar_t *tail = GetCommandLineW();
    if (*tail == L'"') {
        ++tail;
        while (*tail && *tail != L'"')
            ++tail;
        if (*tail)
            ++tail;
    } else {
        while (*tail && *tail != L' ' && *tail != L'\t')
            ++tail;
    }

    if (swprintf(python, PathCapacity, L"%ls\\runtime\\python.exe", directory) < 0 ||
        swprintf(command, PathCapacity, L"\"%ls\" \"%ls\\source\\windows_launcher.py\"%ls",
                 python, directory, tail) < 0) {
        fputws(L"Der Pfad zum Pix-Programm ist zu lang.\n", stderr);
        return 2;
    }

    STARTUPINFOW startup = {0};
    PROCESS_INFORMATION process = {0};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    if (!CreateProcessW(python, command, NULL, NULL, TRUE, 0, NULL, NULL, &startup, &process)) {
        fwprintf(stderr, L"Pix-Laufzeit konnte nicht gestartet werden (Windows-Fehler %lu).\n",
                 GetLastError());
        return 2;
    }

    CloseHandle(process.hThread);
    DWORD status = 2;
    if (WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0)
        GetExitCodeProcess(process.hProcess, &status);
    CloseHandle(process.hProcess);
    return (int)status;
}
