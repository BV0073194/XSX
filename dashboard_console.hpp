#pragma once
#include <io.h>

// A private pair of pipes to the workstation. The guest never sees these handles.
// The display thread sends fixed-size DX12 readbacks. The host acknowledges a
// pause only after all eight VP threads are outside WHP and their device calls.
struct DashboardConsole
{
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    int display = -1;
    atomic<unsigned> key{};
    atomic<bool> closing{}, freeze{};
    atomic<unsigned> parked{};
    bool paused{};
    ULONGLONG nextFrame{};

    DashboardConsole()
    {
        verify(GetFileType(input) == FILE_TYPE_PIPE && GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_PIPE);
        display = _dup(_fileno(stdout));
        verify(display >= 0);
        // Keep the Linux serial log separate from the binary frame stream.
        verify(_dup2(_fileno(stderr), _fileno(stdout)) == 0);
    }
    ~DashboardConsole() { _close(display); }

    void write(const void *data, DWORD bytes)
    {
        DWORD sent{};
        if (!WriteFile(reinterpret_cast<HANDLE>(_get_osfhandle(display)), data, bytes, &sent, nullptr) || sent != bytes)
            closing = true;
    }

    unsigned present(const vector<BYTE> &rgba, unsigned frame)
    {
        if (closing && frame >= 3)
            return 0x80000000u; // The normal guest sync, unmount and shutdown path.
        if (auto now = GetTickCount64(); now < nextFrame)
            Sleep(DWORD(nextFrame - now));
        nextFrame = GetTickCount64() + 33;
        verify(rgba.size() == 640 * 360 * 4);
        write("F", 1);
        write(rgba.data(), DWORD(rgba.size()));
        return key.exchange(0);
    }

    void poll(WHV_PARTITION_HANDLE partition)
    {
        DWORD available{}, got{};
        if (!closing && !key)
        {
            BYTE command{};
            if (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr) ||
                (available && (!ReadFile(input, &command, 1, &got, nullptr) || !got)))
                closing = true;
            else if (command == 'X')
                closing = true;
            else if (command == 'P')
                freeze = true;
            else if (command == 'R')
            {
                if (paused)
                {
                    check(WHvResumePartitionTime(partition));
                    write("R", 1);
                }
                paused = false;
                freeze = false;
            }
            else if (!freeze && ((command >= VK_LEFT && command <= VK_DOWN) || command == VK_RETURN ||
                                command == VK_BACK || command == VK_SPACE))
                key = command;
        }
        if (closing)
        {
            if (paused)
                check(WHvResumePartitionTime(partition));
            paused = false;
            freeze = false;
        }
        if (freeze && !paused)
        {
            if (parked == 8)
            {
                check(WHvSuspendPartitionTime(partition));
                paused = true;
                write("P", 1);
            }
            else
                for (unsigned i = 0; i < 8; ++i)
                    WHvCancelRunVirtualProcessor(partition, i, 0);
        }
    }
};
