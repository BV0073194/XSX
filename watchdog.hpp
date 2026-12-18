#pragma once
inline HRESULT boundedRun(WHV_PARTITION_HANDLE h, unsigned i, WHV_RUN_VP_EXIT_CONTEXT *x, unsigned ms = 2000)
{
    auto deadline = chrono::steady_clock::now() + chrono::milliseconds(ms);
    jthread guard([=](stop_token stop) {
        while (!stop.stop_requested())
        {
            if (chrono::steady_clock::now() >= deadline)
                WHvCancelRunVirtualProcessor(h, i, 0);
            Sleep(1);
        }
    });
    return WHvRunVirtualProcessor(h, i, x, sizeof *x);
}
