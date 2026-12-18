#pragma once
#include <future>
// Single outstanding request. No guest pointers cross the partition.
struct AsyncDisk
{
    VirtualDisk disk;
    array<BYTE, 512> block{};
    future<bool> pending;
    unsigned completions{};
    unsigned command(unsigned op, unsigned val)
    {
        if (op == 4)
        {
            verify(pending.valid());
            if (pending.wait_for(chrono::milliseconds(0)) != future_status::ready)
                return 0;
            verify(pending.get());
            ++completions;
            return 1;
        }
        if (pending.valid())
            return 2;
        if (op >= 0x100 && op < 0x180)
        {
            memcpy(block.data() + 4 * (op - 0x100), &val, 4);
            return 1;
        }
        if (op >= 0x200 && op < 0x280)
        {
            unsigned word;
            memcpy(&word, block.data() + 4 * (op - 0x200), 4);
            return word;
        }
        verify(op == 2 || op == 3);
        if (!val || val >= 128)
            return 3;
        verify(completions < 16);
        pending = async(launch::async, [this, op, val] { return disk.request(op == 2, val, block); });
        return 1;
    }
};
