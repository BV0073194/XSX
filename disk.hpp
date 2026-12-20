#pragma once
#include <span>
#include "disk_image.hpp"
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
        transfer(file, write, sector, block.data());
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
    static void transfer(HANDLE handle, bool write, unsigned sector, void *buffer)
    {
        require(sector < 128);
        require(SetFilePointer(handle, 512 * sector, nullptr, FILE_BEGIN) != INVALID_SET_FILE_POINTER);
        DWORD done = 0;
        require(write ? WriteFile(handle, buffer, 512, &done, nullptr)
                      : ReadFile(handle, buffer, 512, &done, nullptr));
        require(done == 512);
        if (write)
            require(FlushFileBuffers(handle));
    }

  public:
    void open(bool linuxImage = false)
    {
        require(file == INVALID_HANDLE_VALUE);
        constexpr DWORD bytes = 65536;
        PendingDiskImage image(linuxImage ? L".linux.disk" : L".m4.disk", bytes);
        auto handle = image.file.get();
        array<BYTE, 512> header{}, expected{};
        memcpy(expected.data(), linuxImage ? "XSXVM5-DISK" : "XSXVM4-DISK", 11);
        if (image.fresh)
        {
            require(SetFilePointer(handle, bytes, nullptr, FILE_BEGIN) == bytes && SetEndOfFile(handle));
            transfer(handle, true, 0, expected.data());
        }
        transfer(handle, false, 0, header.data());
        require(header == expected);
        file = image.file.release();
    }
};
