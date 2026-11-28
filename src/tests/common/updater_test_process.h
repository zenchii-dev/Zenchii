// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <vector>

#include <windows.h>

#include <catch2/catch_test_macros.hpp>

namespace UpdaterTestProcess {

namespace detail {

inline constexpr UINT kForcedExitCode = 0xFFFFFFFFu;

class ScopedHandle {
public:
    explicit ScopedHandle(HANDLE handle = INVALID_HANDLE_VALUE) : handle_{handle} {}
    ~ScopedHandle() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
    }
    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    HANDLE get() const {
        return handle_;
    }

private:
    HANDLE handle_;
};

inline void TerminateAndReap(HANDLE process) {
    TerminateProcess(process, kForcedExitCode);
    WaitForSingleObject(process, INFINITE);
}

// A job object confines the disposable updater and any process it launches. Closing the job kills
// descendants, so a timed-out or failed test cannot leave a modal updater or health helper behind.
class ScopedProcessTreeJob {
public:
    ScopedProcessTreeJob() {
        job_ = CreateJobObjectW(nullptr, nullptr);
        if (job_ == INVALID_HANDLE_VALUE) {
            return;
        }
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &info, sizeof(info))) {
            CloseHandle(job_);
            job_ = INVALID_HANDLE_VALUE;
        }
    }
    ~ScopedProcessTreeJob() {
        if (job_ != INVALID_HANDLE_VALUE) {
            CloseHandle(job_);
        }
    }
    ScopedProcessTreeJob(const ScopedProcessTreeJob&) = delete;
    ScopedProcessTreeJob& operator=(const ScopedProcessTreeJob&) = delete;

    bool valid() const {
        return job_ != INVALID_HANDLE_VALUE;
    }
    bool Assign(HANDLE process) const {
        return AssignProcessToJobObject(job_, process) == TRUE;
    }

private:
    HANDLE job_{INVALID_HANDLE_VALUE};
};

} // namespace detail

inline int Run(const std::wstring& command, const std::wstring& working_dir, DWORD timeout_ms) {
    detail::ScopedProcessTreeJob job;
    if (!job.valid()) {
        FAIL("Could not create the updater test process job");
        return -1;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');

    if (!CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, working_dir.c_str(), &si, &pi)) {
        FAIL("CreateProcessW failed with error " << GetLastError());
        return -1;
    }
    detail::ScopedHandle process(pi.hProcess);
    detail::ScopedHandle thread(pi.hThread);

    if (!job.Assign(process.get())) {
        const DWORD error = GetLastError();
        detail::TerminateAndReap(process.get());
        FAIL("AssignProcessToJobObject failed with error " << error);
        return -1;
    }
    if (ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
        const DWORD error = GetLastError();
        detail::TerminateAndReap(process.get());
        FAIL("ResumeThread failed with error " << error);
        return -1;
    }

    const DWORD wait = WaitForSingleObject(process.get(), timeout_ms);
    if (wait == WAIT_OBJECT_0) {
        DWORD code = 0;
        if (!GetExitCodeProcess(process.get(), &code)) {
            FAIL("GetExitCodeProcess failed with error " << GetLastError());
            return -1;
        }
        if (code == STILL_ACTIVE) {
            detail::TerminateAndReap(process.get());
            FAIL("Updater process reported STILL_ACTIVE after signaling");
            return -1;
        }
        return static_cast<int>(code);
    }

    const DWORD error = wait == WAIT_FAILED ? GetLastError() : 0;
    detail::TerminateAndReap(process.get());
    if (wait == WAIT_TIMEOUT) {
        FAIL("Updater process did not exit within " << timeout_ms << " ms");
    } else {
        FAIL("WaitForSingleObject failed with error " << error);
    }
    return -1;
}

} // namespace UpdaterTestProcess
