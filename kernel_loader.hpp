#pragma once
namespace boot_probe
{
inline int run(PlatformMode mode = PlatformMode::Recovery)
{
    cout << "Development kernel self-test (independent of Xbox media)" << endl;
    require(verified(payload));
    vector<BYTE> damaged(begin(payload), end(payload));
    damaged[512] ^= 1;
    require(!textSection(damaged).empty() && !verified(damaged));
    for (size_t n = 0; n < sizeof payload; ++n)
        require(textSection(span(payload).first(n)).empty());
    memset(damaged.data() + offsetof(IMAGE_DOS_HEADER, e_lfanew), 0xff, sizeof(LONG));
    require(textSection(damaged).empty());
    cout << "Ed25519 development signature verified. Tampering and truncation rejected." << endl;

    // The embedded probe has no absolute references or firmware dependencies.
    auto code = textSection(payload);
    xbox::lab_boot::Page page{};
    require(!code.empty() && code.size() <= page.size());
    memcpy(page.data(), code.data(), code.size());
    return runPlatform(page, mode);
}
}
