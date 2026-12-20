#pragma once
#include <d3dcompiler.h>
#include <condition_variable>
#include "dashboard_console.hpp"
// Linux vgem user allocation, snapshotted a page at a time at a ring-3 exit.
struct AcceleratedDisplay : BasicScanout<640, 360>
{
    DashboardConsole *console{};
    bool dashboard = false, dashboardTest = false;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pipeline;
    ComPtr<ID3D12Resource> output;
    unsigned submissions = 0;
    void setup(bool show)
    {
        open(show);
        auto luid = dev->GetAdapterLuid();
        ComPtr<IDXGIFactory4> factory;
        ComPtr<IDXGIAdapter1> adapter;
        DXGI_ADAPTER_DESC1 adapterInfo{};
        check(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)));
        check(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter)));
        check(adapter->GetDesc1(&adapterInfo));
        wcout << L"Linux DX12 accelerator: " << adapterInfo.Description << endl;
        SetWindowTextW(window, L"XSX-VM    /    Linux SMP    /    Move mouse to orbit    /    Click or Space for "
                               L"palette    /    Esc closes");
        D3D12_ROOT_PARAMETER params[3]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[2].Constants = {0, 0, 3};
        D3D12_ROOT_SIGNATURE_DESC desc{3, params};
        ComPtr<ID3DBlob> blob, errors;
        check(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors));
        check(dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root)));
        constexpr char source[] =
#include "compute.hlsl.inc"
            ;
        blob.Reset();
        errors.Reset();
        auto hr = D3DCompile(source, sizeof(source) - 1, nullptr, nullptr, nullptr, "main", "cs_5_1",
                             D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &errors);
        if (errors)
            cerr << (char *)errors->GetBufferPointer() << endl;
        check(hr);
        D3D12_COMPUTE_PIPELINE_STATE_DESC state{};
        state.pRootSignature = root.Get();
        state.CS = {blob->GetBufferPointer(), blob->GetBufferSize()};
        check(dev->CreateComputePipelineState(&state, IID_PPV_ARGS(&pipeline)));
        auto buffer = upload->GetDesc();
        buffer.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT};
        check(dev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                           nullptr, IID_PPV_ARGS(&output)));
    }
    // Window input is local to this guest. No global keyboard or mouse hooks.
    unsigned poll()
    {
        RECT area{};
        verify(GetClientRect(window, &area));
        int w = max(1L, area.right), h = max(1L, area.bottom);
        if (!visible)
        {
            if (dashboardTest)
            {
                if (frames == 2)
                {
                    verify(SetWindowPos(window, nullptr, 0, 0, 1280, 720,
                                        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
                    verify(GetClientRect(window, &area) && area.right - area.left > 640 &&
                           area.bottom - area.top > 360);
                }
                if (frames == 2)
                    verify(PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 0));
                if (frames == 4)
                    verify(PostMessageW(window, WM_KEYDOWN, VK_RETURN, 0));
                if (frames == 6)
                    verify(PostMessageW(window, WM_KEYDOWN, VK_BACK, 0));
                if (frames == 8)
                    verify(PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0));
            }
            else
            {
                if (frames == 2 || frames == 4)
                {
                    // The input path below floors client coordinates. Round the
                    // inverse up so an odd client height still maps to row 180.
                    const int x = (w + 3) / 4, y = (h + 1) / 2;
                    verify(x * 640 / w == 160 && y * 360 / h == 180);
                    verify(PostMessageW(window, frames == 2 ? WM_MOUSEMOVE : WM_LBUTTONDOWN,
                                        0, MAKELPARAM(x, y)));
                }
                if (frames == 6)
                    verify(PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 0));
                if (frames == 8)
                    verify(PostMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), 0));
                if (frames == 10)
                    verify(PostMessageW(window, WM_KEYDOWN, VK_SPACE, 0));
            }
        }
        unsigned evt = 0;
        MSG msg{};
        while (PeekMessageW(&msg, window, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_CLOSE || (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE))
                return 0x80000000u;
            if (msg.message == WM_KEYDOWN &&
                (msg.wParam == VK_SPACE || (msg.wParam >= VK_LEFT && msg.wParam <= VK_DOWN) ||
                 msg.wParam == VK_RETURN || msg.wParam == VK_BACK || msg.wParam == 'B'))
            {
                evt = (evt & ~255u) | unsigned(msg.wParam);
                ++keys;
            }
            else if (msg.message == WM_MOUSEMOVE || msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN)
            {
                int x = clamp(int(short(LOWORD(msg.lParam))) * 640 / w, 0, 639);
                int y = clamp(int(short(HIWORD(msg.lParam))) * 360 / h, 0, 359);
                evt = (evt & 0xf00000ffu) | 0x08000000u | (x << 8) | (y << 18);
                if (msg.message == WM_LBUTTONDOWN)
                    evt |= 1u << 28;
                if (msg.message == WM_RBUTTONDOWN)
                    evt |= 1u << 29;
            }
            else if (msg.message == WM_MOUSEWHEEL)
            {
                evt = (evt & ~255u) | (short(HIWORD(msg.wParam)) > 0 ? 1u : 2u);
            }
            else
                DispatchMessageW(&msg);
        }
        if (!visible && frames >= 60)
            return 0xc0000000u;
        if (visible && GetTickCount64() - start >= (preview ? 4000 : 300000))
            return 0x80000000u;
        auto target = start + frames * 1000ULL / 60;
        if (auto now = GetTickCount64(); target > now)
            Sleep(DWORD(target - now));
        return evt;
    }
    unsigned dispatch(vector<BYTE> &data, unsigned op, UINT64 args)
    {
        void *ptr{};
        check(upload->Map(0, nullptr, &ptr));
        memcpy(ptr, data.data(), bytes);
        upload->Unmap(0, nullptr);
        check(allocator->Reset());
        check(list->Reset(allocator.Get(), pipeline.Get()));
        list->SetComputeRootSignature(root.Get());
        list->SetComputeRootShaderResourceView(0, upload->GetGPUVirtualAddress());
        list->SetComputeRootUnorderedAccessView(1, output->GetGPUVirtualAddress());
        UINT32 constants[] = {op, UINT32(args), UINT32(args >> 32)};
        list->SetComputeRoot32BitConstants(2, 3, constants, 0);
        list->Dispatch(width / 8, height / 8, 1);
        auto transition = [&](ID3D12Resource *resource, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Transition = {resource, 0, a, b};
            list->ResourceBarrier(1, &barrier);
        };
        transition(output.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        ComPtr<ID3D12Resource> back;
        if (op == 1 || op == 4)
        {
            if (op == 4 && dashboard)
                SetWindowTextW(window, L"XSX-VM   /   Test Dashboard   /   Arrows move   /   Enter selects   /   Backspace returns   /   Esc exits");
            if (!frames && visible && !console)
                ShowWindow(window, SW_SHOW);
            check(swap->GetBuffer(swap->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&back)));
            D3D12_TEXTURE_COPY_LOCATION texture{}, linear{};
            texture.pResource = back.Get();
            linear.pResource = output.Get();
            linear.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            linear.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, width * 4};
            transition(back.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyTextureRegion(&texture, 0, 0, 0, &linear, nullptr);
            transition(back.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
            linear.pResource = readback.Get();
            list->CopyTextureRegion(&linear, 0, 0, 0, &texture, nullptr);
            transition(back.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
        }
        else
            list->CopyBufferRegion(readback.Get(), 0, output.Get(), 0, bytes);
        transition(output.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        check(list->Close());
        ID3D12CommandList *commands[] = {list.Get()};
        queue->ExecuteCommandLists(1, commands);
        check(queue->Signal(fence.Get(), ++submissions));
        for (int i = 0; i < 2000 && fence->GetCompletedValue() < submissions; i++)
            Sleep(1);
        verify(fence->GetCompletedValue() == submissions);
        check(readback->Map(0, nullptr, &ptr));
        memcpy(data.data(), ptr, bytes);
        readback->Unmap(0, nullptr);
        if (op == 1 || op == 4)
        {
            check(swap->Present(1, 0));
            unsigned hash = 0;
            for (unsigned i = 4; i < bytes; i += 97)
                hash = hash * 31 + data[i];
            if (frames && last != hash)
                ++changes;
            last = hash;
            ++frames;
            if (console && op == 4)
            {
                unsigned command = console->present(data, frames);
                if (command && command < 256)
                    ++keys;
                return command;
            }
            return poll();
        }
        return 0;
    }
};
// One in-flight transfer. The window and queue live on a dedicated host thread
// even when Linux migrates the client to a different VP between submissions.
struct GpuBridge
{
    DashboardConsole *console{};
    static constexpr auto bytes = AcceleratedDisplay::bytes;
    vector<BYTE> data = vector<BYTE>(bytes);
    mutex access, queueLock;
    condition_variable_any wake;
    bool pending = false, visible = false, preview = false;
    bool dashboard = false, dashboardTest = false;
    unsigned op{}, response{}, completed{};
    UINT64 args{};
    exception_ptr error;
    jthread worker;
    ~GpuBridge()
    {
        if (worker.joinable())
        {
            worker.request_stop();
            wake.notify_all();
            worker.join();
        }
    }
    void render(stop_token token)
    {
        unique_ptr<AcceleratedDisplay> gpu;
        unique_lock guard(queueLock);
        while (wake.wait(guard, token, [&] { return pending; }))
        {
            try
            {
                if (op == 2)
                {
                    if (gpu)
                    {
                        cout << "DX12 SMP frames " << gpu->frames << " changes " << gpu->changes << " key events "
                             << gpu->keys << endl;
                        if (!visible && dashboardTest)
                            verify(gpu->frames == 8 && gpu->changes >= 3 && gpu->keys == 3);
                        else if (!visible)
                            verify(gpu->frames == 60 && gpu->changes == 59 && gpu->keys == 2);
                    }
                    gpu.reset();
                    response = 0;
                }
                else
                {
                    if (!gpu)
                    {
                        gpu = make_unique<AcceleratedDisplay>();
                        gpu->console = console;
                        gpu->dashboard = dashboard;
                        gpu->dashboardTest = dashboardTest;
                        gpu->setup(false);
                        gpu->visible = visible;
                        gpu->preview = preview;
                        gpu->start = GetTickCount64();
                    }
                    response = gpu->dispatch(data, op, args);
                    ++completed;
                }
            }
            catch (...)
            {
                error = current_exception();
            }
            pending = false;
            wake.notify_all();
            if (error)
                return;
        }
    }
    void submit(Machine64 &vm, unsigned id, const WHV_RUN_VP_EXIT_CONTEXT &x)
    {
        lock_guard serial(access);
        auto c = x.CpuidAccess;
        verify(c.Rax == LinuxVM::leaf && (x.VpContext.Cs.Selector & 3) == 3 && x.VpContext.InstructionLength == 2);
        unsigned cmd = unsigned(c.Rcx - 0x7100);
        verify(cmd <= 4 && completed < 100000);
        verify(cmd != 4 || dashboard);
        vector<UINT64> addresses;
        if (cmd != 2)
        {
            verify(c.Rbx >= 4096 && c.Rbx % 4096 == 0 && c.Rbx <= 0x7fffffffffffULL - bytes);
            for (unsigned i = 0; i < bytes; i += 4096)
            {
                WHV_TRANSLATE_GVA_RESULT result{};
                WHV_GUEST_PHYSICAL_ADDRESS gpa{};
                check(WHvTranslateGva(vm.h, id, c.Rbx + i,
                                      WHvTranslateGvaFlagValidateRead | WHvTranslateGvaFlagValidateWrite, &result,
                                      &gpa));
                verify(result.ResultCode == WHvTranslateGvaResultSuccess && gpa % 4096 == 0 &&
                       gpa <= (1ULL << 30) - 4096);
                addresses.push_back(gpa);
                memcpy(data.data() + i, vm.ram + gpa, min(bytes - i, 4096u));
            }
        }
        unique_lock guard(queueLock);
        if (!worker.joinable())
            worker = jthread([this](stop_token t) { render(t); });
        op = cmd;
        args = c.Rdx;
        pending = true;
        wake.notify_all();
        wake.wait(guard, [&] { return !pending; });
        if (error)
            rethrow_exception(error);
        for (unsigned i = 0; i < addresses.size(); i++)
            memcpy(vm.ram + addresses[i], data.data() + 4096 * i, min(4096u, bytes - 4096 * i));
        WHV_REGISTER_NAME names[] = {WHvX64RegisterRip, WHvX64RegisterRax};
        WHV_REGISTER_VALUE values[2]{};
        values[0].Reg64 = x.VpContext.Rip + 2;
        values[1].Reg64 = response;
        check(WHvSetVirtualProcessorRegisters(vm.h, id, names, 2, values));
    }
};
