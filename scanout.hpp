#pragma once
// Common swap chain and fixed-size staging resources.
template <unsigned widthPixels, unsigned heightPixels> struct BasicScanout
{
    static constexpr unsigned width = widthPixels, height = heightPixels, bytes = width * height * 4;
    HWND window{};
    bool visible{}, preview{};
    unsigned frames{}, changes{}, last{}, keys{};
    ULONGLONG start{};
    ComPtr<ID3D12Device> dev;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<IDXGISwapChain3> swap;
    ComPtr<ID3D12Resource> upload, readback;
    ComPtr<ID3D12Fence> fence;
    ~BasicScanout()
    {
        if (window && IsWindow(window))
            DestroyWindow(window);
    }
    void open(bool show)
    {
        visible = show;
        RECT rect{0, 0, 960, 540};
        DWORD style = WS_OVERLAPPEDWINDOW;
        AdjustWindowRect(&rect, style, FALSE);
        window = CreateWindowExW(0, L"STATIC",
                                 L"XSX-VM   /   Linux   /   Arrow keys move   /   Space changes color   /   Esc exits",
                                 style, CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
                                 nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        verify(window);
        ComPtr<IDXGIFactory6> factory;
        check(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)));
        ComPtr<IDXGIAdapter1> adapter;
        check(factory->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)));
        DXGI_ADAPTER_DESC1 info{};
        check(adapter->GetDesc1(&info));
        verify(!(info.Flags & DXGI_ADAPTER_FLAG_SOFTWARE));
        check(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev)));
        D3D12_COMMAND_QUEUE_DESC q{};
        check(dev->CreateCommandQueue(&q, IID_PPV_ARGS(&queue)));
        check(dev->CreateCommandAllocator(q.Type, IID_PPV_ARGS(&allocator)));
        check(dev->CreateCommandList(0, q.Type, allocator.Get(), nullptr, IID_PPV_ARGS(&list)));
        check(list->Close());
        check(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = width;
        desc.Height = height;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        ComPtr<IDXGISwapChain1> sc;
        check(factory->CreateSwapChainForHwnd(queue.Get(), window, &desc, nullptr, nullptr, &sc));
        check(sc.As(&swap));
        D3D12_RESOURCE_DESC buf{D3D12_RESOURCE_DIMENSION_BUFFER, 0, bytes, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0},
                                D3D12_TEXTURE_LAYOUT_ROW_MAJOR};
        D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_UPLOAD};
        check(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &buf, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                           IID_PPV_ARGS(&upload)));
        hp.Type = D3D12_HEAP_TYPE_READBACK;
        check(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &buf, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                           IID_PPV_ARGS(&readback)));
        if (show)
            ShowWindow(window, SW_SHOW);
        start = GetTickCount64();
    }
    // CPU framebuffer copy for the Linux and signed research guests.
    unsigned present(Machine64 &vm, unsigned addr)
    {
        return present(vm, addr, [](const MSG &) {});
    }
    template <class KeyEvent>
    unsigned present(Machine64 &vm, unsigned addr, KeyEvent onKey)
    {
        verify(addr >= 4096 && addr % 4096 == 0 && addr <= 0x7fffffff - bytes);
        vector<BYTE> pixels(bytes);
        for (unsigned i = 0; i < bytes; i += 4096)
        {
            WHV_TRANSLATE_GVA_RESULT result{};
            WHV_GUEST_PHYSICAL_ADDRESS gpa{};
            check(WHvTranslateGva(vm.h, 0, addr + i, WHvTranslateGvaFlagValidateRead, &result, &gpa));
            verify(result.ResultCode == WHvTranslateGvaResultSuccess && gpa % 4096 == 0 && gpa <= (512u << 20) - 4096);
            if (vm.ram_size)
                verify(gpa + 4096 <= vm.ram_size);
            memcpy(pixels.data() + i, vm.ram + gpa, min(4096u, bytes - i));
        }
        unsigned hash = 0;
        for (auto c : pixels)
            hash = hash * 31 + c;
        if (frames && hash != last)
            ++changes;
        last = hash;
        void *ptr{};
        check(upload->Map(0, nullptr, &ptr));
        memcpy(ptr, pixels.data(), bytes);
        upload->Unmap(0, nullptr);
        check(allocator->Reset());
        check(list->Reset(allocator.Get(), nullptr));
        ComPtr<ID3D12Resource> back;
        check(swap->GetBuffer(swap->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&back)));
        auto transition = [&](D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Transition = {back.Get(), 0, a, b};
            list->ResourceBarrier(1, &barrier);
        };
        D3D12_TEXTURE_COPY_LOCATION texture{}, linear{};
        texture.pResource = back.Get();
        linear.pResource = upload.Get();
        linear.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        linear.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, width * 4};
        transition(D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyTextureRegion(&texture, 0, 0, 0, &linear, nullptr);
        transition(D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
        linear.pResource = readback.Get();
        list->CopyTextureRegion(&linear, 0, 0, 0, &texture, nullptr);
        transition(D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
        check(list->Close());
        ID3D12CommandList *cmds[] = {list.Get()};
        queue->ExecuteCommandLists(1, cmds);
        check(queue->Signal(fence.Get(), ++frames));
        for (int i = 0; i < 2000 && fence->GetCompletedValue() < frames; ++i)
            Sleep(1);
        verify(fence->GetCompletedValue() == frames);
        check(readback->Map(0, nullptr, &ptr));
        bool same = !memcmp(ptr, pixels.data(), bytes);
        readback->Unmap(0, nullptr);
        verify(same);
        check(swap->Present(1, 0));
        if (!visible && frames == 2)
            verify(PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 0));
        MSG msg{};
        unsigned key = 0;
        while (PeekMessageW(&msg, window, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_CLOSE)
                return 255;
            if (msg.message == WM_KEYDOWN || msg.message == WM_KEYUP)
                onKey(msg);
            if (msg.message == WM_KEYDOWN)
            {
                if (msg.wParam == VK_ESCAPE)
                    return 255;
                if ((msg.wParam >= VK_LEFT && msg.wParam <= VK_DOWN) || msg.wParam == VK_SPACE)
                {
                    key = unsigned(msg.wParam);
                    ++keys;
                }
            }
            else
                DispatchMessageW(&msg);
        }
        if (!visible && frames >= 60)
            return 255;
        if (visible && GetTickCount64() - start >= (preview ? 4000 : 300000))
            return 255;
        auto target = start + frames * 1000ULL / 60;
        auto now = GetTickCount64();
        if (target > now)
            Sleep(DWORD(target - now));
        return key;
    }
};

using Scanout = BasicScanout<320, 180>;
