#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <TlHelp32.h>
#undef PROCESSENTRY32
#undef Process32First
#undef Process32Next
#include "Windows/HideWindowsPlatformTypes.h"
#endif

class FTextGenServerLease final
{
public:
    FTextGenServerLease() = default;
    FTextGenServerLease(const FTextGenServerLease&) = delete;
    FTextGenServerLease& operator=(const FTextGenServerLease&) = delete;

    ~FTextGenServerLease()
    {
#if PLATFORM_WINDOWS
        if (Lease) ::CloseHandle(Lease);
#endif
    }

    bool TryAcquire(uint32 RouterPid, FString& Error)
    {
#if PLATFORM_WINDOWS
        if (!Reserve(TEXT("Global\\TextGen.ManagedLocalServer"), Error)) return false;

        // Router mode uses one parent and one direct model worker. Reject unrelated
        // copies even if they use a different runtime, directory, port or user.
        HANDLE Snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (Snapshot == INVALID_HANDLE_VALUE)
        {
            Error = TEXT("Cannot inspect running llama.cpp servers.");
            return false;
        }
        PROCESSENTRY32W Entry{};
        Entry.dwSize = sizeof(Entry);
        bool bFoundRouter = false;
        bool bFoundWorker = false;
        bool bConflict = false;
        for (BOOL More = ::Process32FirstW(Snapshot, &Entry); More; More = ::Process32NextW(Snapshot, &Entry))
        {
            if (FCString::Stricmp(Entry.szExeFile, TEXT("llama-server.exe")) != 0) continue;
            if (!AcceptProcess(RouterPid, Entry.th32ProcessID, Entry.th32ParentProcessID, bFoundRouter, bFoundWorker))
            {
                Error = FString::Printf(TEXT("Another llama.cpp process is present (PID %u). Refusing concurrent inference."), uint32(Entry.th32ProcessID));
                bConflict = true;
                break;
            }
        }
        const DWORD Result = ::GetLastError();
        ::CloseHandle(Snapshot);
        if (bConflict) return false;
        if (Result != ERROR_NO_MORE_FILES || (RouterPid && !bFoundRouter))
        {
            Error = TEXT("Could not verify the owned llama.cpp process tree.");
            return false;
        }
        return true;
#else
        Error = TEXT("Managed inference requires Windows.");
        return false;
#endif
    }

private:
#if PLATFORM_WINDOWS
    friend class FTextGenServerOwnershipTest;
    HANDLE Lease = nullptr;

    bool Reserve(const TCHAR* Name, FString& Error)
    {
        if (Lease) return true;
        // Object existence is the lease. No wait, thread affinity or abandoned lock.
        HANDLE Candidate = ::CreateEventW(nullptr, true, false, Name);
        if (!Candidate || ::GetLastError() == ERROR_ALREADY_EXISTS)
        {
            if (Candidate) ::CloseHandle(Candidate);
            Error = TEXT("Cannot acquire exclusive TextGen server ownership. Another instance may be active.");
            return false;
        }
        Lease = Candidate;
        return true;
    }

    static bool AcceptProcess(uint32 Router, uint32 Pid, uint32 Parent, bool& FoundRouter, bool& FoundWorker)
    {
        if (!Router) return false;
        if (Pid == Router && Parent == FPlatformProcess::GetCurrentProcessId() && !FoundRouter)
        {
            FoundRouter = true;
            return true;
        }
        if (Parent != Router || FoundWorker) return false;
        FoundWorker = true;
        return true;
    }
#endif
};
