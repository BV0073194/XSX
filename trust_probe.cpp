// Read-only diagnostic for installed Windows trust providers.
// This probe never loads code from the subject or grants guest execution.
#include <filesystem>
#include <iostream>
#include <windows.h>
#include <wincrypt.h>
#include <mssip.h>
#include <softpub.h>

#include <wintrust.h>

int wmain(int argc, wchar_t **argv)
{
    if (argc < 2)
        return 2;
    int result = 0;
    for (int i = 1; i < argc; i++)
    {
        std::error_code ec;
        auto path = std::filesystem::absolute(argv[i], ec);
        if (ec || !std::filesystem::is_regular_file(path, ec))
            return 2;
        GUID sip{};
        std::wcout << path.filename().wstring() << L" ";
        if (!CryptSIPRetrieveSubjectGuid(path.c_str(), nullptr, &sip))
        {
            const DWORD failure = GetLastError();
            std::wcout << L"SIP lookup failed 0x" << std::hex << failure << std::endl;
            result = 1;
            continue;
        }
        WINTRUST_FILE_INFO subject{};
        subject.cbStruct = sizeof(subject);
        subject.pcwszFilePath = path.c_str();
        WINTRUST_DATA data{};
        data.cbStruct = sizeof(data);
        data.dwUIChoice = WTD_UI_NONE;
        data.fdwRevocationChecks = WTD_REVOKE_NONE;
        data.dwUnionChoice = WTD_CHOICE_FILE;
        data.pFile = &subject;
        data.dwStateAction = WTD_STATEACTION_VERIFY;
        data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
        GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
        const LONG status = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &policy, &data);
        data.dwStateAction = WTD_STATEACTION_CLOSE;
        WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &policy, &data);
        std::wcout << L"SIP identified, offline Authenticode status 0x" << std::hex << status << std::endl;
        if (status != ERROR_SUCCESS)
            result = 1;
    }
    return result;
}

