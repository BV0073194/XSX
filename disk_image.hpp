#pragma once
#include <cstdio>
#include <memory>
#include <string>
#include <windows.h>

// Own the exclusive handle until the caller has validated the image header.
struct PendingDiskImage
{
    std::unique_ptr<void, decltype(&CloseHandle)> file{nullptr, CloseHandle};
    bool fresh;

    PendingDiskImage(const wchar_t *suffix, DWORD bytes)
    {
        wchar_t path[MAX_PATH]{};
        auto n = GetModuleFileNameW(nullptr, path, MAX_PATH);
        if (!n)
            throw HRESULT_FROM_WIN32(GetLastError());
        if (n >= MAX_PATH)
            throw HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
        std::wstring name(path);
        name += suffix;
        HANDLE opened = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                    FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        const DWORD status = GetLastError();
        if (opened == INVALID_HANDLE_VALUE)
        {
            std::fprintf(stderr, "CreateFileW(%ls) failed (Win32 %lu)\n", name.c_str(), status);
            throw HRESULT_FROM_WIN32(status);
        }
        file.reset(opened);
        fresh = status != ERROR_ALREADY_EXISTS;
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(opened, &info))
            throw HRESULT_FROM_WIN32(GetLastError());
        if (info.nNumberOfLinks != 1 || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
            (!fresh && (info.nFileSizeHigh || info.nFileSizeLow != bytes)))
            throw HRESULT(E_FAIL);
    }
};
