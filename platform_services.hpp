#pragma once
#include <Xinput.h>

// Local services for the signed research probe. This is separate from the
// publisher and platform decisions made for recovery media.
namespace boot_probe
{
enum class PlatformMode { Recovery, Test, Interactive, Services };
using Screen = BasicScanout<128, 72>;

inline unsigned navigation(const XINPUT_GAMEPAD &pad)
{
    unsigned buttons = pad.wButtons & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT |
                                       XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN |
                                       XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B);
    constexpr int threshold = 16000;
    if (pad.sThumbLX < -threshold) buttons |= XINPUT_GAMEPAD_DPAD_LEFT;
    if (pad.sThumbLX > threshold) buttons |= XINPUT_GAMEPAD_DPAD_RIGHT;
    if (pad.sThumbLY < -threshold) buttons |= XINPUT_GAMEPAD_DPAD_DOWN;
    if (pad.sThumbLY > threshold) buttons |= XINPUT_GAMEPAD_DPAD_UP;
    // Opposing directions on an axis cancel.
    if ((buttons & 3) == 3) buttons &= ~3u;
    if ((buttons & 12) == 12) buttons &= ~12u;
    return buttons;
}

inline unsigned keyboard(unsigned key)
{
    switch (key)
    {
    case VK_LEFT: return XINPUT_GAMEPAD_DPAD_LEFT;
    case VK_RIGHT: return XINPUT_GAMEPAD_DPAD_RIGHT;
    case VK_UP: return XINPUT_GAMEPAD_DPAD_UP;
    case VK_DOWN: return XINPUT_GAMEPAD_DPAD_DOWN;
    case VK_SPACE: return XINPUT_GAMEPAD_A;
    case 'B': return XINPUT_GAMEPAD_B;
    default: return 0;
    }
}

struct KeyboardState
{
    unsigned held{}, pressed{}, previous{};
    void observe(const MSG &msg)
    {
        const unsigned button = keyboard(unsigned(msg.wParam));
        if (msg.message == WM_KEYUP)
            held &= ~button;
        // Bit 30 distinguishes autorepeat, including repeats after a focus change.
        else if (!(msg.lParam & (1LL << 30)) && !(held & button))
        {
            held |= button;
            pressed |= button;
        }
    }
    unsigned sample(bool focused)
    {
        if (!focused)
            held = pressed = previous = 0;
        // Latch short taps. If a new press followed a release between samples,
        // send the release first so the guest can see the next rising edge.
        const unsigned buttons = (held | pressed) & ~(previous & pressed);
        pressed &= ~buttons;
        previous = buttons;
        return buttons;
    }
};

struct Controller
{
    DWORD slot = XUSER_MAX_COUNT;
    ULONGLONG retry{};
    template <class ReadState>
    unsigned poll(bool focused, unsigned buttons, ULONGLONG now, ReadState read)
    {
        if (!focused)
            return 0;
        XINPUT_STATE state{};
        const auto combine = [&](XINPUT_GAMEPAD pad) {
            pad.wButtons |= WORD(buttons);
            return navigation(pad);
        };
        if (slot < XUSER_MAX_COUNT)
        {
            if (read(slot, &state) == ERROR_SUCCESS)
                return combine(state.Gamepad);
            slot = XUSER_MAX_COUNT;
            return combine({});
        }
        if (now >= retry)
        {
            retry = now + 1500;
            for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i)
                if (read(i, &state) == ERROR_SUCCESS)
                {
                    slot = i;
                    return combine(state.Gamepad);
                }
        }
        return combine({});
    }
};

// Only the signed research guest requests these two documented Hv#1 services.
inline WHV_SYNTHETIC_PROCESSOR_FEATURES_BANKS serviceFeatures()
{
    WHV_SYNTHETIC_PROCESSOR_FEATURES_BANKS available{}, requested{};
    UINT32 written{};
    check(WHvGetCapability(WHvCapabilityCodeSyntheticProcessorFeaturesBanks,
                           &available, sizeof available, &written));
    require(written == sizeof available && available.BanksCount >= 1);
    requested.BanksCount = 1;
    requested.Bank0.HypervisorPresent = 1;
    requested.Bank0.Hv1 = 1;
    requested.Bank0.AccessVpIndex = 1;
    requested.Bank0.AccessPartitionReferenceCounter = 1;
    if ((available.Bank0.AsUINT64 & requested.Bank0.AsUINT64) != requested.Bank0.AsUINT64)
    {
        cerr << "WHP lacks the Hv#1 processor index or partition reference counter" << endl;
        throw HRESULT(E_NOTIMPL);
    }
    return requested;
}

inline UINT64 referenceTime(const Machine64 &vm)
{
    UINT64 ticks{};
    UINT32 written{};
    check(WHvGetPartitionProperty(vm.h, WHvPartitionPropertyCodeReferenceTime, &ticks, sizeof ticks, &written));
    require(written == sizeof ticks);
    return ticks;
}

inline WHV_X64_IO_PORT_ACCESS_CONTEXT resumeProbe(Machine64 &vm, unsigned vp, UINT64 &next)
{
    WHV_REGISTER_NAME rip = WHvX64RegisterRip;
    WHV_REGISTER_VALUE value{};
    require(next >= 0x8000 && next < 0x8200);
    value.Reg64 = next;
    check(WHvSetVirtualProcessorRegisters(vm.h, vp, &rip, 1, &value));
    auto x = vm.step(vp);
    require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess && x.IoPortAccess.AccessInfo.IsWrite &&
            x.IoPortAccess.AccessInfo.AccessSize == 4 && x.VpContext.InstructionLength == 2);
    next = x.VpContext.Rip + x.VpContext.InstructionLength;
    return x.IoPortAccess;
}

inline const UINT64 *vpTimes(const Machine64 &vm)
{
    return reinterpret_cast<const UINT64 *>(vm.ram + 0x6080);
}

inline UINT64 startServices(Machine64 &vm, UINT64 entry)
{
    require(vm.created == xbox::Profile::processors);
    const auto samples = vpTimes(vm);
    UINT64 displayEntry{};
    for (unsigned vp = 0; vp < vm.created; ++vp)
    {
        UINT64 next = entry;
        const auto before = referenceTime(vm);
        const auto reply = resumeProbe(vm, vp, next);
        const auto after = referenceTime(vm);
        require(reply.PortNumber == 0xeb && UINT32(reply.Rax) == vp);
        require(samples[vp] >= before && samples[vp] <= after && samples[vp] > (vp ? samples[vp - 1] : 0));
        if (!vp)
            displayEntry = next;
    }
    cout << "Hv#1 processor indices 0-7 verified, partition clock " << samples[0] << " to "
         << samples[7] << " ticks (100 ns)" << endl;
    return displayEntry;
}

inline void testMissingServices(const xbox::lab_boot::Page &page, WHV_SYNTHETIC_PROCESSOR_FEATURES_BANKS features)
{
    // Withhold each service in turn. The same signed guest must reject the
    // incomplete feature set before attempting either MSR or drawing a frame.
    for (bool clock : {false, true})
    {
        Machine64 vm;
        features.Bank0.AccessVpIndex = !clock;
        features.Bank0.AccessPartitionReferenceCounter = clock;
        vm.syntheticFeatures = features;
        auto copy = page;
        auto next = xbox::lab_boot::startGuest(vm, copy);
        const auto reply = resumeProbe(vm, 0, next);
        require(reply.PortNumber == 0xec && UINT32(reply.Rax) == (clock ? 0x02u : 0x40u));
        require(vpTimes(vm)[0] == 0);
    }
    cout << "PASS guest refused missing reference clock and missing VP index" << endl;
}

struct DisplaySession
{
    // See firmware/signed/probe.s. The first 64 bytes remain the VP mailboxes.
    struct Mailbox
    {
        UINT32 sequence, buttons, acknowledged, previous, focus, active;
        UINT64 frameTicks;
    };
    static_assert(offsetof(Mailbox, frameTicks) == 24 && sizeof(Mailbox) == 32);
    static constexpr unsigned surface = 0x10000;
    static_assert(Screen::bytes == 9 * 4096);
    Machine64 &vm;
    UINT64 next;
    Mailbox &box;
    UINT32 sequence{};

    DisplaySession(Machine64 &machine, UINT64 resume)
        : vm(machine), next(resume), box(*reinterpret_cast<Mailbox *>(machine.ram + 0x6040))
    {
        // Identity-map only the new display buffer, writable and non-executable.
        vm.map(surface, Screen::bytes, WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite);
        auto pt = reinterpret_cast<UINT64 *>(vm.ram + 0x4000);
        for (unsigned addr = surface; addr < surface + Screen::bytes; addr += 4096)
            pt[addr / 4096] = 0x8000000000000063ULL | addr;
    }

    WHV_X64_IO_PORT_ACCESS_CONTEXT exchange(unsigned request, unsigned buttons)
    {
        box.sequence = request;
        box.buttons = buttons;
        return resumeProbe(vm, 0, next);
    }

    void submit(unsigned buttons)
    {
        const auto lastFrame = box.frameTicks;
        const auto before = referenceTime(vm);
        auto reply = exchange(++sequence, buttons);
        require(reply.PortNumber == 0xea && UINT32(reply.Rax) == sequence && box.acknowledged == sequence &&
                box.previous == buttons && box.focus < 4 && box.active < 16);
        require(box.frameTicks > lastFrame && box.frameTicks >= before && box.frameTicks <= referenceTime(vm));
    }

    UINT64 frameMilliseconds() const { return box.frameTicks / 10000; }

    void expectRejected(unsigned request, unsigned buttons)
    {
        const auto before = box;
        auto reply = exchange(request, buttons);
        require(reply.PortNumber == 0xef && box.acknowledged == before.acknowledged &&
                box.previous == before.previous && box.focus == before.focus && box.active == before.active &&
                box.frameTicks == before.frameTicks);
    }

    void expect(unsigned buttons, unsigned focus, unsigned active)
    {
        submit(buttons);
        require(box.focus == focus && box.active == active);
        const auto pixels = reinterpret_cast<const UINT32 *>(vm.ram + surface);
        for (unsigned i = 0; i < 4; ++i)
        {
            unsigned corner = (3 + (i / 2) * 36) * Screen::width + 4 + (i % 2) * 64;
            require(pixels[corner] == (i == focus ? 0xffd8fac1u : 0xff513924u));
            require(pixels[corner + 15 * Screen::width + 28] ==
                    ((active & (1u << i)) ? 0xff9cbb17u : 0xff382716u));
        }
    }
};

inline void checkClockResume(DisplaySession &session, bool report)
{
    // All VPs are stopped at their I/O exits. Running one would resume time.
    auto &vm = session.vm;
    session.expect(0, 0, 0);
    check(WHvSuspendPartitionTime(vm.h));
    const auto paused = referenceTime(vm);
    Sleep(15);
    const auto stillPaused = referenceTime(vm);
    check(WHvResumePartitionTime(vm.h));
    require(paused >= session.box.frameTicks && stillPaused == paused);
    session.expect(0, 0, 0);
    require(session.box.frameTicks > paused);
    cout << "PASS WHP partition time stayed fixed while suspended and resumed in the guest" << endl;
    if (report)
    {
        cout << R"({"kind":"whp.hv1.v1","vp_ticks":[)";
        for (unsigned i = 0; i < vm.created; ++i)
            cout << (i ? "," : "") << vpTimes(vm)[i];
        cout << R"(],"paused":)" << paused << R"(,"resumed":)" << session.box.frameTicks << "}" << endl;
    }
}

inline int runPlatform(xbox::lab_boot::Page &page, PlatformMode mode)
{
    static_assert(xbox::Profile::processors == 8);
    cout << "WHP lab guest: code GPA 0x5000 / VA 0x8000, mailboxes VA 0x9000" << endl;
    if (mode == PlatformMode::Recovery)
        return xbox::lab_boot::execute(page);
    Machine64 vm;
    vm.syntheticFeatures = serviceFeatures();
    if (mode == PlatformMode::Test)
        testMissingServices(page, vm.syntheticFeatures);
    auto resume = xbox::lab_boot::startGuest(vm, page);
    DisplaySession session(vm, startServices(vm, resume));
    if (mode == PlatformMode::Services || mode == PlatformMode::Test)
        checkClockResume(session, mode == PlatformMode::Services);
    if (mode == PlatformMode::Services)
        return 0;
    Screen screen;
    Controller controller;
    KeyboardState keys;
    const auto present = [&] {
        return screen.present(vm, session.surface, [&](const MSG &msg) { keys.observe(msg); });
    };
    screen.open(false);
    if (mode == PlatformMode::Test)
    {
        session.expect(0, 0, 0);
        screen.present(vm, session.surface);
        XINPUT_GAMEPAD pad{};
        bool connected = true;
        const auto read = [&](DWORD slot, XINPUT_STATE *state) -> DWORD {
            if (!connected || slot != 2)
                return ERROR_DEVICE_NOT_CONNECTED;
            state->Gamepad = pad;
            return ERROR_SUCCESS;
        };
        pad.sThumbLX = 3000;
        session.expect(controller.poll(true, 0, 0, read), 0, 0);
        require(controller.slot == 2);
        // The second hidden presentation posts a right arrow to this window.
        unsigned key = screen.present(vm, session.surface);
        require(key == VK_RIGHT);
        session.expect(controller.poll(true, keyboard(key), 10, read), 1, 0);
        pad.wButtons = XINPUT_GAMEPAD_A;
        session.expect(controller.poll(true, 0, 20, read), 1, 2);
        session.expect(controller.poll(true, 0, 30, read), 1, 2);
        pad.wButtons |= XINPUT_GAMEPAD_DPAD_LEFT;
        session.expect(controller.poll(false, 0, 40, read), 1, 2);
        connected = false;
        session.expect(controller.poll(true, 0, 50, read), 1, 2);
        require(controller.slot == XUSER_MAX_COUNT);
        session.expect(controller.poll(true, keyboard(VK_SPACE), 60, read), 1, 0);
        connected = true;
        pad.sThumbLX = -22000;
        pad.sThumbLY = -24000;
        pad.wButtons = 0;
        session.expect(controller.poll(true, 0, 1600, read), 2, 0);
        require(controller.slot == 2);
        pad.wButtons = XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_DPAD_UP;
        require(navigation(pad) == 0);
        session.expect(0, 2, 0);
        pad = {};
        pad.wButtons = XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_A;
        session.expect(navigation(pad), 0, 1);
        screen.present(vm, session.surface);
        session.expectRejected(session.sequence, XINPUT_GAMEPAD_B);
        session.expectRejected(session.sequence + 1, 0x80000000u);
        session.expect(XINPUT_GAMEPAD_B, 0, 0);
        screen.present(vm, session.surface);
        require(screen.changes == 2);
        connected = false;
        const auto post = [&](UINT message, unsigned vk, LPARAM flags = 0) {
            require(PostMessageW(screen.window, message, vk, flags));
        };
        const auto sample = [&](bool focused, unsigned expected, unsigned focus, unsigned active) {
            require(present() != 255);
            unsigned buttons = controller.poll(focused, keys.sample(focused), session.frameMilliseconds(), read);
            require(buttons == expected);
            session.expect(buttons, focus, active);
        };
        const auto tap = [&](unsigned vk) {
            post(WM_KEYDOWN, vk);
            post(WM_KEYUP, vk);
        };
        post(WM_KEYDOWN, VK_SPACE);
        sample(true, XINPUT_GAMEPAD_A, 0, 1);
        sample(true, XINPUT_GAMEPAD_A, 0, 1);
        post(WM_KEYDOWN, VK_SPACE, 1LL << 30);
        sample(true, XINPUT_GAMEPAD_A, 0, 1);
        sample(false, 0, 0, 1);
        post(WM_KEYDOWN, VK_SPACE, 1LL << 30);
        sample(true, 0, 0, 1);
        post(WM_KEYUP, VK_SPACE);
        tap(VK_SPACE);
        sample(true, XINPUT_GAMEPAD_A, 0, 0);
        tap(VK_SPACE);
        sample(true, 0, 0, 0);
        sample(true, XINPUT_GAMEPAD_A, 0, 1);
        sample(true, 0, 0, 1);
        tap(VK_RIGHT);
        tap(VK_SPACE);
        sample(true, XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_A, 1, 3);
        sample(true, 0, 1, 3);
        tap('B');
        sample(true, XINPUT_GAMEPAD_B, 1, 0);
        sample(true, 0, 1, 0);
        require(screen.changes == 7);
        cout << "PASS guest timestamps on " << session.sequence << " frames, rejected requests left time unchanged" << endl;
        cout << "PASS keyboard hold, autorepeat, focus loss, short taps, chords and B clear" << endl;
        cout << "PASS signed WHP input, simulated controller, rejected stale and invalid requests, D3D12 readback" << endl;
        return 0;
    }
    screen.visible = true;
    SetWindowTextW(screen.window, L"XSX research guest   |   D-pad / arrows move   |   A / Space toggles   |   B clears   |   Esc exits");
    ShowWindow(screen.window, SW_SHOW);
    unsigned buttons = 0;
    for (;;)
    {
        session.submit(buttons);
        if (present() == 255)
            return 0;
        const bool focused = GetForegroundWindow() == screen.window;
        buttons = controller.poll(focused, keys.sample(focused), session.frameMilliseconds(), XInputGetState);
    }
}
}
