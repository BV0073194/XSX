#pragma once
// Use Machine64's existing RX code and NX data mappings, with one mailbox per VP.
namespace boot_probe
{
inline int runPlatform(xbox::lab_boot::Page &page)
{
    static_assert(xbox::Profile::processors == 8);
    cout << "WHP lab guest: code GPA 0x5000 / VA 0x8000, mailboxes VA 0x9000" << endl;
    return xbox::lab_boot::execute(page);
}
}
