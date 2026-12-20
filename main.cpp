#define NOMINMAX
#include <algorithm>
#include <array>
#include <atomic>
#include <d3d12.h>
#include <dstorage.h>
#include <dxgi1_6.h>
#include <intrin.h>
#include <iostream>
#include <map>
#include <thread>
#include <vector>
#include <windows.h>
#include <winhvplatform.h>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
using namespace std;
void check(HRESULT hr)
{
    if (FAILED(hr))
        throw hr;
}
void require(bool ok)
{
    if (!ok)
        throw HRESULT(E_FAIL);
}

unsigned detect()
{
    int brand[12]{};
    for (int i = 0; i < 3; i++)
        __cpuid(brand + 4 * i, 0x80000002 + i);
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    require(GlobalMemoryStatusEx(&m));
    cout << reinterpret_cast<char *>(brand) << " RAM MiB " << (m.ullTotalPhys >> 20) << endl;
    DWORD n = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &n);
    vector<BYTE> buf(n);
    require(GetLogicalProcessorInformationEx(RelationProcessorCore,
                                             (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf.data(), &n));
    map<int, unsigned> classes;
    unsigned count = 0;
    for (DWORD i = 0; i < n;)
    {
        auto p = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf.data() + i);
        classes[p->Processor.EfficiencyClass]++;
        count++;
        i += p->Size;
    }
    for (auto [id, num] : classes)
        cout << "Efficiency class " << id << " cores " << num << endl;
    return clamp(count > 2 ? count - 2 : 1u, 1u, 32u);
}

// One producer per logical lane. Capacity must divide into whole lane groups.
struct alignas(64) Slot
{
    atomic<unsigned> turn{};
    array<unsigned, 4096> data;
};
void awaitTurn(Slot &s, unsigned expected)
{
    for (auto t = s.turn.load(); t != expected; t = s.turn.load())
        s.turn.wait(t);
}
uint64_t run(unsigned lanes, unsigned depth, unsigned jobs)
{
    const unsigned cap = lanes * depth;
    auto ring = make_unique<Slot[]>(cap);
    vector<jthread> workers;
    auto begin = chrono::steady_clock::now();
    for (unsigned lane = 0; lane < lanes; lane++)
    {
        workers.emplace_back([&, lane] {
            for (unsigned i = lane; i < jobs; i += lanes)
            {
                auto &s = ring[i % cap];
                awaitTurn(s, 2 * (i / cap));
                for (unsigned j = 0; j < s.data.size(); j++)
                    s.data[j] = (i * 2654435761u) ^ j;
                s.turn.store(2 * (i / cap) + 1);
                s.turn.notify_one();
            }
        });
    }
    uint64_t hash = 0;
    for (unsigned i = 0; i < jobs; i++)
    {
        auto &s = ring[i % cap];
        awaitTurn(s, 2 * (i / cap) + 1);
        unsigned sum = 0;
        for (auto x : s.data)
            sum += x;
        hash = hash * 131 + sum + s.data.front();
        s.turn.store(2 * (i / cap) + 2);
        s.turn.notify_one();
    }
    workers.clear();
    double seconds = chrono::duration<double>(chrono::steady_clock::now() - begin).count();
    cout << lanes << " lanes " << cap << " slots " << jobs * sizeof(Slot::data) / 1e9 / seconds
         << " payload GB/s checksum " << hash << endl;
    return hash;
}

#include "watchdog.hpp"
int guest()
{
    BOOL present{};
    check(WHvGetCapability(WHvCapabilityCodeHypervisorPresent, &present, sizeof present, nullptr));
    if (!present)
    {
        cout << "Hypervisor absent\n";
        return 77;
    }
    struct VM
    {
        WHV_PARTITION_HANDLE h{};
        void *page{};
        bool vp = false;
        ~VM()
        {
            if (vp)
                WHvDeleteVirtualProcessor(h, 0);
            if (h)
                WHvDeletePartition(h);
            if (page)
                VirtualFree(page, 0, MEM_RELEASE);
        }
    } vm;
    check(WHvCreatePartition(&vm.h));
    UINT32 one = 1;
    check(WHvSetPartitionProperty(vm.h, WHvPartitionPropertyCodeProcessorCount, &one, sizeof one));
    check(WHvSetupPartition(vm.h));
    vm.page = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    require(vm.page != nullptr);
    // Guest bytes only, see GUEST-LICENSE.txt
    // bits 16: mov ax,40 / add ax,2 / hlt
    constexpr BYTE code[] = {0xb8, 40, 0, 0x83, 0xc0, 2, 0xf4};
    memcpy(static_cast<BYTE *>(vm.page) + 4080, code, sizeof code);
    check(WHvMapGpaRange(vm.h, vm.page, 0x1000ULL, 4096, WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagExecute));
    check(WHvCreateVirtualProcessor(vm.h, 0, 0));
    vm.vp = true;
    WHV_REGISTER_NAME regs[] = {WHvX64RegisterCs, WHvX64RegisterRip, WHvX64RegisterRflags};
    WHV_REGISTER_VALUE values[3]{};
    values[0].Segment.Base = 0;
    values[0].Segment.Limit = 0xffff;
    values[0].Segment.Attributes = 0x9b;
    values[1].Reg64 = 0x1ff0;
    values[2].Reg64 = 2;
    check(WHvSetVirtualProcessorRegisters(vm.h, 0, regs, 3, values));
    WHV_RUN_VP_EXIT_CONTEXT exit{};
    check(boundedRun(vm.h, 0, &exit));
    cout << "WHP exit " << exit.ExitReason << endl;
    if (exit.ExitReason == WHvRunVpExitReasonMemoryAccess)
        cout << "GPA " << hex << exit.MemoryAccess.Gpa << endl;
    require(exit.ExitReason == WHvRunVpExitReasonX64Halt);
    WHV_REGISTER_NAME name = WHvX64RegisterRax;
    WHV_REGISTER_VALUE val{};
    check(WHvGetVirtualProcessorRegisters(vm.h, 0, &name, 1, &val));
    require(val.Reg16 == 42);
    cout << "Guest AX=42\n";
    return 0;
}
void storage()
{
    static array<BYTE, 65536> src{}, dst{};
    for (unsigned i = 0; i < src.size(); i++)
        src[i] = BYTE(i * 31);
    ComPtr<IDStorageFactory> f;
    check(DStorageGetFactory(IID_PPV_ARGS(&f)));
    DSTORAGE_QUEUE_DESC d{};
    d.SourceType = DSTORAGE_REQUEST_SOURCE_MEMORY;
    d.Capacity = DSTORAGE_MIN_QUEUE_CAPACITY;
    ComPtr<IDStorageQueue> q;
    check(f->CreateQueue(&d, IID_PPV_ARGS(&q)));
    ComPtr<IDStorageStatusArray> status;
    check(f->CreateStatusArray(1, "copy", IID_PPV_ARGS(&status)));
    DSTORAGE_REQUEST r{};
    r.Options.SourceType = d.SourceType;
    r.Options.DestinationType = DSTORAGE_REQUEST_DESTINATION_MEMORY;
    r.Source.Memory = {src.data(), 65536};
    r.Destination.Memory = {dst.data(), 65536};
    r.UncompressedSize = 65536;
    q->EnqueueRequest(&r);
    q->EnqueueStatus(status.Get(), 0);
    q->Submit();
    for (int i = 0; i < 5000 && !status->IsComplete(0); i++)
        Sleep(1);
    check(status->GetHResult(0));
    require(src == dst);
    cout << "DirectStorage verified 64 KiB\n";
}
#include "frame.hpp"
void gpu(const BYTE *pixels = nullptr, bool visible = false)
{
    ComPtr<IDXGIFactory6> f;
    check(CreateDXGIFactory2(0, IID_PPV_ARGS(&f)));
    ComPtr<IDXGIAdapter1> a;
    check(f->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)));
    DXGI_ADAPTER_DESC1 info{};
    check(a->GetDesc1(&info));
    require(!(info.Flags & DXGI_ADAPTER_FLAG_SOFTWARE));
    wcout << info.Description << " VRAM MiB " << (info.DedicatedVideoMemory >> 20) << endl;
    ComPtr<ID3D12Device> dev;
    check(D3D12CreateDevice(a.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev)));
    D3D12_COMMAND_QUEUE_DESC qd{};
    ComPtr<ID3D12CommandQueue> q;
    check(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&q)));
    ComPtr<ID3D12CommandAllocator> alloc;
    check(dev->CreateCommandAllocator(qd.Type, IID_PPV_ARGS(&alloc)));
    ComPtr<ID3D12GraphicsCommandList> list;
    check(dev->CreateCommandList(0, qd.Type, alloc.Get(), nullptr, IID_PPV_ARGS(&list)));
    if (pixels)
        return presentFrame(f.Get(), dev.Get(), q.Get(), list.Get(), pixels, visible);
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC tex{D3D12_RESOURCE_DIMENSION_TEXTURE2D,
                            0,
                            256,
                            256,
                            1,
                            1,
                            DXGI_FORMAT_R8G8B8A8_UNORM,
                            {1, 0},
                            D3D12_TEXTURE_LAYOUT_UNKNOWN,
                            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
    ComPtr<ID3D12Resource> rt;
    check(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &tex, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                       IID_PPV_ARGS(&rt)));
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1};
    ComPtr<ID3D12DescriptorHeap> heap;
    check(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap)));
    auto handle = heap->GetCPUDescriptorHandleForHeapStart();
    dev->CreateRenderTargetView(rt.Get(), nullptr, handle);
    float color[] = {0, 1, 0, 1};
    list->ClearRenderTargetView(handle, color, 0, nullptr);
    check(list->Close());
    ComPtr<ID3D12Fence> fence;
    check(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    ID3D12CommandList *lists[] = {list.Get()};
    q->ExecuteCommandLists(1, lists);
    check(q->Signal(fence.Get(), 1));
    for (int i = 0; i < 5000 && !fence->GetCompletedValue(); i++)
        Sleep(1);
    require(fence->GetCompletedValue() == 1);
    cout << "D3D12 clear completed\n";
}
#include "boot.hpp"
#include "vm64.hpp"
#include "diagnostics.hpp"
#include "linuxvm.hpp"
#include "smplinux.hpp"
#include "xbox_vm_config.hpp"
#include "platform_services.hpp"
#include "xvd_access.hpp"
#include "boot_auth.hpp"
#include "kernel_loader.hpp"
#include "m17/boot_manager.cpp"
#include "m18/runtime.hpp"
#include "m25/provider.hpp"

int wmain(int argc, wchar_t **argv)
try
{
    wstring_view selected = argc > 1 ? argv[1] : L"all";
    if (selected == L"--vm-state") return testHypervisorDiagnostics();
    if (selected == L"--xbox")
        return xbox::runProfile(argc, argv);
    string mode;
    for (auto ch : selected)
    {
        if (ch > 127) return 2;
        mode.push_back(static_cast<char>(ch));
    }
    if (mode == "net-bounds")
        return netBounds();
    if (mode == "virtqueue")
        return testVirtqueue();
    if (mode == "dashboard-console" && argc == 2)
    {
        DashboardConsole console;
        return smpBoot(true, true, false, true, false, &console);
    }
    if (mode == "dashboard" || mode == "dashboard-test")
        return smpBoot(mode == "dashboard", true, false, true, mode == "dashboard-test");
    if (mode == "linux7" || mode == "linux7-test" || mode == "linux7-preview")
        return smpBoot(mode == "linux7", true, mode == "linux7-preview");
    if (mode == "linux8" || mode == "shell")
        return smpBoot(mode == "shell");
    if (mode == "linux" || mode == "linux-show" || mode == "linux-preview")
        return linuxBoot(mode != "linux", mode == "linux-preview");
    if (mode == "reject")
    {
        UINT64 ignored{};
        return bootOnce(ignored, false, true);
    }
    if (mode == "boot" || mode == "show" || mode == "all")
    {
        auto result = boot(mode == "show");
        if (result || mode != "all")
            return result;
    }
    if (mode == "long64" || mode == "protect" || mode == "smp" || mode == "devices" || mode == "watchdog" ||
        mode == "apic" || mode == "eight" || mode == "paging" || mode == "displaydisk")
        return milestone(mode);
    if (mode == "diagnostics")
        return testHypervisorDiagnostics();
    if ((mode=="m25-stream" || mode=="m25-test" || mode=="m27-test" || mode=="m27-stream") && argc<=3) {
        wstring_view size=argc==3?argv[2]:L"4";
        unsigned gib=size==L"4"?4:size==L"8"?8:size==L"16"?16:0;
        if(!gib) return 2;
        return m25::start(mode=="m25-test" || mode=="m27-test", gib, mode.starts_with("m27"));
    }
    if ((mode=="m21-stream" || mode=="m21-test") && argc<=3) {
        wstring_view size=argc==3?argv[2]:L"4";
        unsigned gib=size==L"4"?4:size==L"8"?8:size==L"16"?16:0;
        if(!gib) return 2;
        return m18::start(mode=="m21-test",true,true,gib);
    }
    if (mode=="m20-stream" && argc==2) return m18::start(false,true,true);
    if (mode=="m20-test" && argc==2) return m18::start(true,true,true);
    if (mode=="m19-stream" && argc==2) return m18::start(false,true);
    if (mode=="m19-test" && argc==2) {m19::negativeTests(); return m18::start(true,true);}
    if (mode == "m18-stream" && argc == 2) return m18::start(false);
    if (mode == "m18-test" && argc == 2) return m18::start(true);
    if (mode == "m17-integration" && argc == 3) return m17::Manager{}.run(argv[2], true);
    if (mode == "m17-test" && argc==2) return m17::Manager{}.run(nullptr);
    if (mode == "m17" && argc<=3) return m17::Manager{}.run(argc==3?argv[2]:L"build/recovery.ntfs");
    if (mode == "xbox-boot-test" && argc == 2)
        return boot_probe::run(boot_probe::PlatformMode::Test);
    if (mode == "platform-services" && argc == 2)
        return boot_probe::run(boot_probe::PlatformMode::Services);
    if (mode == "platform-input" && argc == 2)
        return boot_probe::run(boot_probe::PlatformMode::Interactive);
    if (mode == "xbox-boot" && (argc<=3 || (argc==5 && wstring_view(argv[3])==L"--public-key")))
    {
        if (int rc = boot_probe::run())
            return rc;
        m17::Trace trace;
        const auto result = inspectXboxRecovery(argc >= 3 ? argv[2] : L"build/recovery.ntfs", trace,
                                                XboxProvider{}, argc == 5 ? argv[4] : nullptr);
        return result.exitCode();
    }
    if (mode == "scheduler" || mode == "all")
    {
        auto n = detect();
        auto ref = run(1, 1, 16387);
        require(ref == run(3, 2, 16387));
        require(ref == run(n, 8, 16387));
    }
    if (mode == "gpu" || mode == "all")
        gpu();
    if (mode == "storage" || mode == "all")
        storage();
    if (mode == "all")
        for (auto test : {"long64", "protect", "smp", "devices", "watchdog", "apic", "eight", "paging", "displaydisk"})
            if (auto rc = milestone(test))
                return rc;
    if (mode == "guest" || mode == "all")
        return guest();
    return mode == "scheduler" || mode == "gpu" || mode == "storage" ? 0 : 2;
}
catch (HRESULT hr)
{
    cerr << "Failure 0x" << hex << hr << endl;
    return 1;
}
