#pragma once
// Applied to the dedicated Linux runner before loading the kernel or creating a VP.
struct LinuxLimits
{
    HANDLE job{};
    ~LinuxLimits()
    {
        if (job)
            CloseHandle(job);
    }
    void apply()
    {
        job = CreateJobObjectW(nullptr, nullptr);
        verify(job != nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
        lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        lim.BasicLimitInformation.ActiveProcessLimit = 1;
        lim.ProcessMemoryLimit = 2048ULL * 1024 * 1024;
        verify(SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim));
        verify(AssignProcessToJobObject(job, GetCurrentProcess()));
        BOOL member = FALSE;
        verify(IsProcessInJob(GetCurrentProcess(), job, &member) && member);
        PROCESS_MITIGATION_CHILD_PROCESS_POLICY child{};
        child.NoChildProcessCreation = 1;
        verify(SetProcessMitigationPolicy(ProcessChildProcessPolicy, &child, sizeof child));
        PROCESS_MITIGATION_IMAGE_LOAD_POLICY image{};
        image.NoRemoteImages = 1;
        image.NoLowMandatoryLabelImages = 1;
        verify(SetProcessMitigationPolicy(ProcessImageLoadPolicy, &image, sizeof image));
        HANDLE token{};
        verify(OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token));
        bool dropped = AdjustTokenPrivileges(token, TRUE, nullptr, 0, nullptr, nullptr) != FALSE;
        CloseHandle(token);
        verify(dropped);
        cout << "Linux job: one process, 2048 MiB commit cap, child creation blocked, privileges disabled" << endl;
    }
};
