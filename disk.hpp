#pragma once
#include <span>
// Private, fixed-size image beside the executable. Sector zero is host metadata.
struct VirtualDisk
{
    VirtualDisk() = default;
    VirtualDisk(const VirtualDisk &) = delete;
    VirtualDisk &operator=(const VirtualDisk &) = delete;
    bool request(bool write, unsigned sector, span<BYTE, 512> block)
    {
        if (sector == 0 || sector >= 128)
            return false;
        transfer(write, sector, block.data());
        return true;
    }

  private:
    HANDLE file = INVALID_HANDLE_VALUE;

  public:
    ~VirtualDisk()
    {
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
    }

  private:
    void transfer(bool write, unsigned sector, void *buffer)
    {
        require(sector < 128);
        require(SetFilePointer(file, 512 * sector, nullptr, FILE_BEGIN) != INVALID_SET_FILE_POINTER);
        DWORD done = 0;
        require(write ? WriteFile(file, buffer, 512, &done, nullptr) : ReadFile(file, buffer, 512, &done, nullptr));
        require(done == 512);
        if (write)
            require(FlushFileBuffers(file));
    }

  public:
    void open(bool linuxImage = false)
    {
        wchar_t path[MAX_PATH]{};
        auto n = GetModuleFileNameW(nullptr, path, MAX_PATH);
        require(n && n < MAX_PATH);
        wstring name(path);
        name += linuxImage ? L".linux.disk" : L".m4.disk";
        file = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                           FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        auto existing = GetLastError() == ERROR_ALREADY_EXISTS;
        require(file != INVALID_HANDLE_VALUE);
        BY_HANDLE_FILE_INFORMATION info{};
        require(GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1 &&
                !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT));
        array<BYTE, 512> header{}, expected{};
        memcpy(expected.data(), linuxImage ? "XSXVM5-DISK" : "XSXVM4-DISK", 11);
        if (!existing)
        {
            require(SetFilePointer(file, 65536, nullptr, FILE_BEGIN) == 65536 && SetEndOfFile(file));
            transfer(true, 0, expected.data());
        }
        else
            require(info.nFileSizeHigh == 0 && info.nFileSizeLow == 65536);
        transfer(false, 0, header.data());
        require(header == expected);
    }
};
