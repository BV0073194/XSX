#pragma once
void presentFrame(IDXGIFactory6 *factory, ID3D12Device *dev, ID3D12CommandQueue *queue, ID3D12GraphicsCommandList *list,
                  const BYTE *pixels, bool visible)
{
    struct Window
    {
        HWND h = CreateWindowExW(0, L"STATIC", L"XSX-VM | Eight CPU framebuffer", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                                 CW_USEDEFAULT, 540, 560, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        ~Window()
        {
            if (IsWindow(h))
                DestroyWindow(h);
        }
    } win;
    require(win.h != nullptr);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = desc.Height = 64;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> swap;
    check(factory->CreateSwapChainForHwnd(queue, win.h, &desc, nullptr, nullptr, &swap));
    ComPtr<ID3D12Resource> back, upload, readback;
    check(swap->GetBuffer(0, IID_PPV_ARGS(&back)));
    D3D12_RESOURCE_DESC buf{D3D12_RESOURCE_DIMENSION_BUFFER, 0, 16384, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0},
                            D3D12_TEXTURE_LAYOUT_ROW_MAJOR};
    D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_UPLOAD};
    check(dev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buf, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                       IID_PPV_ARGS(&upload)));
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    check(dev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buf, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                       IID_PPV_ARGS(&readback)));
    void *ptr{};
    check(upload->Map(0, nullptr, &ptr));
    memcpy(ptr, pixels, 16384);
    upload->Unmap(0, nullptr);
    auto transition = [&](D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
        D3D12_RESOURCE_BARRIER b{};
        b.Transition = {back.Get(), 0, from, to};
        list->ResourceBarrier(1, &b);
    };
    D3D12_TEXTURE_COPY_LOCATION texture{}, linear{};
    texture.pResource = back.Get();
    linear.pResource = upload.Get();
    linear.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    linear.PlacedFootprint.Footprint = {desc.Format, 64, 64, 1, 256};
    transition(D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST);
    list->CopyTextureRegion(&texture, 0, 0, 0, &linear, nullptr);
    transition(D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
    linear.pResource = readback.Get();
    list->CopyTextureRegion(&linear, 0, 0, 0, &texture, nullptr);
    transition(D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
    check(list->Close());
    ID3D12CommandList *commands[] = {list};
    ComPtr<ID3D12Fence> fence;
    check(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    queue->ExecuteCommandLists(1, commands);
    check(queue->Signal(fence.Get(), 1));
    for (int i = 0; i < 4000 && !fence->GetCompletedValue(); i++)
        Sleep(1);
    require(fence->GetCompletedValue() == 1);
    check(readback->Map(0, nullptr, &ptr));
    bool same = memcmp(ptr, pixels, 16384) == 0;
    readback->Unmap(0, nullptr);
    require(same);
    if (visible)
        ShowWindow(win.h, SW_SHOWNOACTIVATE);
    HRESULT hr = swap->Present(1, 0);
    check(hr);
    cout << "DX12 verified 4096 pixels, Present HRESULT " << hex << hr << dec << endl;
    if (visible)
    {
        auto until = GetTickCount64() + 4000;
        while (IsWindow(win.h) && GetTickCount64() < until)
        {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                DispatchMessageW(&msg);
            Sleep(10);
        }
    }
}
