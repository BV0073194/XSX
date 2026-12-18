#pragma once
// Legacy VirtIO PCI transport, one split queue. No indirect descriptors or MSI.
struct VirtioBlock
{
    static constexpr unsigned capacity = 64u << 20, limit = 1u << 30, N = 128;
    static constexpr UINT32 bar = 0xc000;
    HANDLE file = INVALID_HANDLE_VALUE;
    BYTE *mem{};
    bool fresh = false;
    // Existing Linux disks keep the 4 KiB private header. Archive media is raw.
    UINT64 mediumBytes = capacity;
    UINT32 dmaStart = 0, dmaEnd = limit;
    bool readOnly = false;
    UINT64 sectors() const
    {
        return (mediumBytes + 511) / 512;
    }
    void attachReadOnly(HANDLE source, BYTE *ram, UINT32 first, UINT32 bytes, UINT64 length,
                        UINT32 backingBytes = limit)
    {
        verify(file == INVALID_HANDLE_VALUE && ram && bytes >= 16384 && backingBytes <= (2u << 30) &&
               first <= backingBytes && bytes <= backingBytes - first && length && length <= INT64_MAX);
        LARGE_INTEGER actual{};
        verify(GetFileSizeEx(source, &actual) && UINT64(actual.QuadPart) == length);
        verify(DuplicateHandle(GetCurrentProcess(), source, GetCurrentProcess(), &file, GENERIC_READ, FALSE, 0));
        mediumBytes = length;
        dmaStart = first;
        dmaEnd = first + bytes;
        mem = ram;
        readOnly = true;
    }
    UINT32 command = 0, pfn = 0, features = 0, status = 0, selected = 0, isr = 0, base = bar | 1;
    UINT16 last = 0;
    unsigned reads = 0, writes = 0, flushes = 0;
    ~VirtioBlock()
    {
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
    }
    void open(BYTE *ram, bool user)
    {
        mem = ram;
        wchar_t path[MAX_PATH]{};
        auto n = GetModuleFileNameW(nullptr, path, MAX_PATH);
        verify(n && n < MAX_PATH);
        wstring name(path);
        name += user ? L".data.vblk" : L".m6-test.vblk";
        file = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                           FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        fresh = GetLastError() != ERROR_ALREADY_EXISTS;
        verify(file != INVALID_HANDLE_VALUE);
        BY_HANDLE_FILE_INFORMATION info{};
        verify(GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1 &&
               !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT));
        BYTE signature[16] = "XSXVM6-BLOCK";
        DWORD done{};
        if (fresh)
        {
            verify(WriteFile(file, signature, sizeof signature, &done, nullptr) && done == sizeof signature);
            verify(SetFilePointer(file, capacity + 4096, nullptr, FILE_BEGIN) == capacity + 4096 && SetEndOfFile(file));
            verify(FlushFileBuffers(file));
        }
        else
        {
            BYTE actual[16]{};
            verify(info.nFileSizeHigh == 0 && info.nFileSizeLow == capacity + 4096 &&
                   ReadFile(file, actual, sizeof actual, &done, nullptr) && done == sizeof actual &&
                   !memcmp(actual, signature, 16));
        }
    }
    UINT32 pci(unsigned offset, bool write, UINT32 val)
    {
        if (write)
        {
            if (offset == 4)
                command = val & 7;
            if (offset == 16)
                base = (val & 0xffffffc0u) | 1;
            return 0;
        }
        UINT32 value = 0;
        switch (offset & ~3u)
        {
        case 0:
            value = 0x10011af4;
            break;
        case 4:
            value = command;
            break;
        case 8:
            value = 0x01000000;
            break;
        case 16:
            value = base;
            break;
        case 44:
            value = 0x00021af4;
            break;
        case 60:
            value = 0x105;
            break;
        }
        return value >> (8 * (offset % 4));
    }
    template <class T> T get(UINT64 address)
    {
        verify(address >= dmaStart && address <= dmaEnd - sizeof(T));
        T val;
        memcpy(&val, mem + address, sizeof val);
        return val;
    }
    template <class T> void put(UINT64 address, T val)
    {
        verify(address >= dmaStart && address <= dmaEnd - sizeof(T));
        memcpy(mem + address, &val, sizeof val);
    }
    struct Descriptor
    {
        UINT64 addr;
        UINT32 len;
        UINT16 flags, next;
    };
    static_assert(sizeof(Descriptor) == 16);
    UINT32 service(unsigned head, UINT64 queue)
    {
        array<bool, N> visited{};
        vector<Descriptor> chain;
        unsigned i = head;
        for (;;)
        {
            verify(i < N && !visited[i]);
            visited[i] = true;
            auto d = get<Descriptor>(queue + 16 * i);
            verify(d.flags < 4 && d.addr >= dmaStart && d.addr < dmaEnd && d.len <= dmaEnd - d.addr);
            chain.push_back(d);
            if (!(d.flags & 1))
                break;
            i = d.next;
        }
        auto header = chain.front(), tail = chain.back();
        verify(chain.size() >= 2 && header.flags == 1 && header.len >= 16 && tail.flags == 2 && tail.len == 1);
        auto op = get<UINT32>(header.addr);
        auto sector = get<UINT64>(header.addr + 8);
        UINT32 produced = 1;
        BYTE result = 0;
        if (readOnly && (op == 1 || op == 4))
            result = 1;
        else if (op == 4)
        {
            verify(chain.size() == 2 && FlushFileBuffers(file));
            ++flushes;
        }
        else if (op == 8)
        {
            verify(chain.size() == 3 && chain[1].flags == 3 && chain[1].len >= 20);
            constexpr char serial[20] = "XSXVM6";
            memcpy(mem + chain[1].addr, serial, 20);
            produced += 20;
        }
        else if (op <= 1)
        {
            UINT64 total = 0;
            for (size_t j = 1; j + 1 < chain.size(); j++)
            {
                verify(chain[j].flags == (op ? 1 : 3));
                total += chain[j].len;
            }
            if (!total || total > (4u << 20) || total % 512 || sector >= sectors() || total / 512 > sectors() - sector)
                result = 1;
            else
            {
                LARGE_INTEGER off{};
                off.QuadPart = LONGLONG(sector * 512 + (readOnly ? 0 : 4096));
                verify(SetFilePointerEx(file, off, nullptr, FILE_BEGIN));
                UINT64 remaining = mediumBytes - sector * 512;
                for (size_t j = 1; j + 1 < chain.size(); j++)
                {
                    auto d = chain[j];
                    DWORD n{}, bytes = DWORD((std::min)(remaining, UINT64(d.len)));
                    if (bytes)
                        verify((op ? WriteFile(file, mem + d.addr, bytes, &n, nullptr)
                                   : ReadFile(file, mem + d.addr, bytes, &n, nullptr)) &&
                               n == bytes);
                    remaining -= bytes;
                    if (!op)
                    {
                        memset(mem + d.addr + bytes, 0, d.len - bytes);
                        produced += d.len;
                    }
                }
                if (op)
                    ++writes;
                else
                    ++reads;
            }
        }
        else
            result = 2;
        put(tail.addr, result);
        return produced;
    }
    void kick()
    {
        verify((command & 4) && (status & 4) && pfn && UINT64(pfn) * 4096 >= dmaStart && pfn < dmaEnd / 4096 - 1);
        UINT64 queue = UINT64(pfn) << 12, avail = queue + N * 16, used = queue + 4096;
        auto end = get<UINT16>(avail + 2);
        verify(UINT16(end - last) <= N);
        MemoryBarrier();
        while (last != end)
        {
            auto head = get<UINT16>(avail + 4 + 2 * (last % N));
            auto len = service(head, queue);
            auto slot = used + 4 + 8 * (last % N);
            put(slot, UINT32(head));
            put(slot + 4, len);
            MemoryBarrier();
            put(used + 2, UINT16(++last));
            isr = 1;
        }
    }
    UINT32 access(unsigned reg, bool write, UINT32 val)
    {
        if (write)
        {
            switch (reg)
            {
            case 4:
                features = val;
                break;
            case 8:
                pfn = val;
                last = 0;
                break;
            case 14:
                selected = val;
                break;
            case 16:
                verify(!val);
                kick();
                break;
            case 18:
                status = val;
                if (!val)
                {
                    pfn = last = 0;
                    selected = features = isr = 0;
                }
                break;
            }
            return 0;
        }
        switch (reg)
        {
        case 0:
            return readOnly ? (1u << 5) : (1u << 9);
        case 4:
            return features;
        case 8:
            return pfn;
        case 12:
            return selected ? 0 : N;
        case 14:
            return selected;
        case 18:
            return status;
        case 19: {
            auto previous = isr;
            isr = 0;
            return previous;
        }
        case 20:
        case 21:
        case 22:
        case 23:
        case 24:
        case 25:
        case 26:
        case 27:
            return UINT32(sectors() >> (8 * (reg - 20)));
        default:
            return 0;
        }
    }
};

// Exercise rejection before any host file is opened.
inline int testVirtqueue()
{
    VirtioBlock dev;
    array<BYTE, 16384> ram{};
    dev.mem = ram.data();
    auto rejects = [&](auto test) {
        try
        {
            test();
        }
        catch (HRESULT hr)
        {
            if (hr == E_FAIL)
                return;
            throw;
        }
        throw HRESULT(E_UNEXPECTED);
    };
    dev.command = 4;
    dev.status = 4;
    dev.pfn = VirtioBlock::limit / 4096;
    rejects([&] { dev.kick(); });
    dev.pfn = 1;
    dev.put(6146, UINT16(129));
    rejects([&] { dev.kick(); });
    dev.put(6146, UINT16(1));
    dev.put(4096, VirtioBlock::Descriptor{512, 16, 1, 0});
    rejects([&] { dev.kick(); });
    dev.put(4096, VirtioBlock::Descriptor{VirtioBlock::limit - 1, 16, 1, 1});
    rejects([&] { dev.kick(); });
    dev.put(4096, VirtioBlock::Descriptor{512, 16, 1, 1});
    dev.put(4112, VirtioBlock::Descriptor{1024, 512, 3, 2});
    dev.put(4128, VirtioBlock::Descriptor{256, 1, 2, 0});
    dev.put(520, UINT64(-1));
    dev.kick();
    verify(ram[256] == 1 && dev.reads == 0 && dev.writes == 0 && dev.get<UINT16>(8194) == 1);
    cout << "Queue bounds, descriptor cycle, address overflow and invalid sector rejected" << endl;
    return 0;
}
