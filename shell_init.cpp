// SPDX-License-Identifier: 0BSD
// Freestanding Linux x86-64 PID 1. Only fixed argument vectors reach execve.
using Str = const char *;
static constexpr char graphics[] = "/bin/xsx-gpu";
static long call(long n, long a = 0, long b = 0, long c = 0)
{
    asm volatile("syscall" : "+a"(n) : "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory");
    return n;
}
[[noreturn]] static void finish(bool success)
{
    asm volatile("cpuid; ud2" : : "a"(0x58535835), "c"(6), "b"(success ? 1 : 2) : "rdx", "memory");
    __builtin_unreachable();
}
static void require(bool ok)
{
    if (!ok)
        finish(false);
}
static bool waitFor(long pid)
{
    int status{};
    register long r10 asm("r10") = 0;
    long rc = 61;
    asm volatile("syscall" : "+a"(rc) : "D"(pid), "S"(&status), "d"(0), "r"(r10) : "rcx", "r11", "memory");
    return rc == pid && status == 0;
}
template <class... Args> static long spawn(Str app, Args... args)
{
    Str argv[] = {app, args..., nullptr};
    static Str env[] = {"PATH=/bin", "TERM=dumb", "HOME=/data", "PS1=xsx# ", nullptr};
    long pid = call(57);
    require(pid >= 0);
    if (!pid)
    {
        if (app == graphics)
        {
            long fd = call(2, (long)"/tmp/gpu.log", 577, 0600);
            if (fd < 0)
                call(60, 126);
            call(33, fd, 1);
            call(33, fd, 2);
            call(3, fd);
        }
        call(59, (long)(app[0] == '/' ? app : "/bin/busybox"), (long)argv, (long)env);
        call(60, 127);
    }
    return pid;
}
template <class... Args> static bool run(Args... args)
{
    return waitFor(spawn(args...));
}
template <class... Args> static void must(Args... args)
{
    if (!run(args...))
    {
        run("echo", "Guest command failed", args...);
        run("sleep", "1");
        finish(false);
    }
}
extern "C" void startup()
{
    must("/bin/busybox", "--install", "-s", "/bin");
    must("mount", "-t", "devtmpfs", "devtmpfs", "/dev");
    must("mount", "-t", "proc", "proc", "/proc");
    must("mount", "-t", "sysfs", "sysfs", "/sys");
    must("grep", "-qx", "0-7", "/sys/devices/system/cpu/online");
    must("echo", "ONLINE=0-7");
    must("grep", "-w", "acpi_pm", "/sys/devices/system/clocksource/clocksource0/available_clocksource");
    must("echo", "ACPI_PM_READY");
    must("grep", "MemTotal", "/proc/meminfo");
    must("awk", "/MemTotal/{ok=$2>900000} END{exit !ok}", "/proc/meminfo");
    run("date", "-u");
    must("ip", "link", "set", "lo", "up");
    must("ip", "link", "set", "eth0", "up");
    must("ip", "addr", "add", "192.0.2.2/24", "dev", "eth0");
    must("ping", "-c", "1", "-W", "2", "192.0.2.1");
    run("grep", "-E", "ttyS0|virtio", "/proc/interrupts");
    must(graphics, "probe");
    must("cat", "/tmp/gpu.log");
    must("test", "-b", "/dev/vda");
    if (run("grep", "-qw", "xsx_new", "/proc/cmdline"))
        must("mke2fs", "-F", "-L", "XSXDATA", "/dev/vda");
    must("mount", "-t", "ext2", "-o", "nosuid,nodev", "/dev/vda", "/data");
    run("df", "-h", "/data");
    require(call(80, (long)"/data") == 0);
    if (run("grep", "-qw", "xsx_dashboard", "/proc/cmdline"))
    {
        must("echo", "DASHBOARD_READY");
        if (run("grep", "-qw", "xsx_dashboard_test", "/proc/cmdline"))
            must("/bin/xsx-dashboard", "test");
        else
            must("/bin/xsx-dashboard");
        must("sync");
        require(call(80, (long)"/") == 0);
        must("umount", "/data");
        must("echo", "DASHBOARD_CLOSED");
        run("sleep", "1");
        finish(true);
    }
    run("dmesg", "-n", "4");
    long gpu = 0;
    if (run("grep", "-qw", "xsx_graphics", "/proc/cmdline"))
    {
        gpu = spawn(graphics);
        must("echo", "Escape closes the display.");
    }
    must("echo", "Type exit to sync and stop. Interactive sessions have a 30-minute limit.");
    must("echo", "SHELL_READY");
    bool ok = run("setsid", "cttyhack", "/bin/sh", "-i");
    if (gpu)
    {
        must("echo", "Waiting for the graphics client. Press Escape in its window to finish.");
        ok = waitFor(gpu) && ok;
        run("cat", "/tmp/gpu.log");
    }
    require(call(80, (long)"/") == 0);
    call(162);
    must("umount", "/data");
    must("echo", "UNMOUNTED");
    run("sleep", "1");
    finish(ok);
}
asm(".global _start\n_start:\ncall startup\nud2");
