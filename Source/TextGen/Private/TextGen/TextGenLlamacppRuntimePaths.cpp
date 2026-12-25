#include "TextGenLlamacppRuntimePaths.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

THIRD_PARTY_INCLUDES_START
#include <libzip/zip.h>
THIRD_PARTY_INCLUDES_END

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
    bool IsSafeRelativeArchivePath(const FString& Path)
    {
        FString Normalized = Path;
        Normalized.ReplaceInline(TEXT("\\"), TEXT("/"));
        return !Normalized.IsEmpty()
            && !Normalized.StartsWith(TEXT("/"))
            && !Normalized.Contains(TEXT(":"))
            && !Normalized.Equals(TEXT(".."))
            && !Normalized.StartsWith(TEXT("../"))
            && !Normalized.Contains(TEXT("/../"));
    }

    int32 QueryNvidiaCudaDriverVersion()
    {
#if PLATFORM_WINDOWS
        HMODULE Module = ::LoadLibraryW(L"nvcuda.dll");
        if (!Module)
        {
            return 0;
        }
        ON_SCOPE_EXIT { ::FreeLibrary(Module); };
        using FCuDriverGetVersion = int(__stdcall*)(int*);
        const FCuDriverGetVersion GetVersion = reinterpret_cast<FCuDriverGetVersion>(
            ::GetProcAddress(Module, "cuDriverGetVersion"));
        int DriverVersion = 0;
        if (!GetVersion || GetVersion(&DriverVersion) != 0)
        {
            return 0;
        }
        return DriverVersion;
#else
        return 0;
#endif
    }
}

namespace TextGenLlamacppRuntimePaths
{
    FString GetBackendDirectoryName(const ETextGenLlamacppBackend Backend)
    {
        switch (Backend)
        {
        case ETextGenLlamacppBackend::CUDA12: return TEXT("cuda-12");
        case ETextGenLlamacppBackend::Vulkan: return TEXT("vulkan");
        case ETextGenLlamacppBackend::CUDA13:
        default: return TEXT("cuda-13");
        }
    }

    FString GetWritableRoot()
    {
        return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TextGen/Runtimes/Llamacpp/Win64"));
    }

    FString GetWritableRuntimeDirectory(const FString& Tag, const ETextGenLlamacppBackend Backend)
    {
        return FPaths::Combine(GetWritableRoot(), GetBackendDirectoryName(Backend), Tag);
    }

    FString GetShippedRuntimeDirectory(const FString& Tag, const ETextGenLlamacppBackend Backend)
    {
        return FPaths::Combine(FPlatformProcess::BaseDir(), TEXT("TextGen/Runtimes/Llamacpp/Win64"),
            GetBackendDirectoryName(Backend), Tag);
    }

    FString GetShippedRuntimeArchivePath(const FString& Tag, const ETextGenLlamacppBackend Backend)
    {
        return FPaths::Combine(GetShippedRuntimeDirectory(Tag, Backend), TEXT("runtime.zip"));
    }

    bool HasRuntimeInventory(const FString& Directory, const ETextGenLlamacppBackend Backend)
    {
        if (!FPaths::FileExists(FPaths::Combine(Directory, TEXT("llama-server.exe"))))
        {
            return false;
        }
        if (Backend == ETextGenLlamacppBackend::Vulkan)
        {
            return FPaths::FileExists(FPaths::Combine(Directory, TEXT("ggml-vulkan.dll")));
        }
        TArray<FString> Files;
        IFileManager::Get().FindFiles(Files, *FPaths::Combine(Directory, TEXT("*.dll")), true, false);
        return Files.ContainsByPredicate([](const FString& Name)
            { return Name.StartsWith(TEXT("cudart"), ESearchCase::IgnoreCase); })
            && Files.ContainsByPredicate([](const FString& Name)
            { return Name.StartsWith(TEXT("cublas"), ESearchCase::IgnoreCase); });
    }

    bool ResolveRuntimeDirectory(const FString& Tag, const ETextGenLlamacppBackend Backend,
        FString& OutDirectory)
    {
        if (Tag.IsEmpty())
        {
            return false;
        }
        const FString Writable = GetWritableRuntimeDirectory(Tag, Backend);
        if (HasRuntimeInventory(Writable, Backend))
        {
            OutDirectory = Writable;
            return true;
        }
        const FString Shipped = GetShippedRuntimeDirectory(Tag, Backend);
        if (HasRuntimeInventory(Shipped, Backend))
        {
            OutDirectory = Shipped;
            return true;
        }
        return false;
    }

    bool IsBackendSupportedByHostDriver(const ETextGenLlamacppBackend Backend)
    {
        if (Backend == ETextGenLlamacppBackend::Vulkan)
        {
            return true;
        }
        const int32 DriverVersion = QueryNvidiaCudaDriverVersion();
        if (Backend == ETextGenLlamacppBackend::CUDA13)
        {
            return DriverVersion >= 13000;
        }
        return DriverVersion >= 12040;
    }

    bool EnsureShippedRuntimeExtracted(
        const FString& Tag,
        const ETextGenLlamacppBackend Backend,
        FString& OutDirectory,
        FString& OutError)
    {
        OutError.Reset();
        if (ResolveRuntimeDirectory(Tag, Backend, OutDirectory))
        {
            return true;
        }

        const FString ArchivePath = GetShippedRuntimeArchivePath(Tag, Backend);
        if (!FPaths::FileExists(ArchivePath))
        {
            return false;
        }

        const FString TargetDir = GetWritableRuntimeDirectory(Tag, Backend);
        const FString BackendRoot = FPaths::GetPath(TargetDir);
        const FString StagingDir = FPaths::Combine(
            BackendRoot, TEXT(".staging-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
        IFileManager::Get().MakeDirectory(*StagingDir, true);
        ON_SCOPE_EXIT
        {
            IFileManager::Get().DeleteDirectory(*StagingDir, false, true);
        };

        int ZipError = 0;
        FTCHARToUTF8 ArchiveUtf8(*ArchivePath);
        zip_t* Archive = zip_open(ArchiveUtf8.Get(), ZIP_RDONLY, &ZipError);
        if (!Archive)
        {
            OutError = FString::Printf(TEXT("Failed to open packaged llama.cpp archive: %s"), *ArchivePath);
            return false;
        }
        ON_SCOPE_EXIT { zip_close(Archive); };

        const zip_int64_t EntryCount = zip_get_num_entries(Archive, 0);
        for (zip_uint64_t Index = 0; Index < static_cast<zip_uint64_t>(EntryCount); ++Index)
        {
            zip_stat_t Stat;
            zip_stat_init(&Stat);
            if (zip_stat_index(Archive, Index, 0, &Stat) != 0 || !Stat.name)
            {
                OutError = TEXT("Packaged llama.cpp archive entry metadata is corrupt.");
                return false;
            }
            const FString Entry = UTF8_TO_TCHAR(Stat.name);
            if (!IsSafeRelativeArchivePath(Entry))
            {
                OutError = TEXT("Packaged llama.cpp archive contains an unsafe path.");
                return false;
            }
            if (Entry.EndsWith(TEXT("/")))
            {
                continue;
            }
            const FString OutputFile = FPaths::Combine(StagingDir, Entry);
            IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutputFile), true);
            zip_file_t* Input = zip_fopen_index(Archive, Index, 0);
            TUniquePtr<IFileHandle> Output(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*OutputFile));
            if (!Input || !Output)
            {
                if (Input) { zip_fclose(Input); }
                OutError = FString::Printf(TEXT("Failed to extract packaged llama.cpp file: %s"), *Entry);
                return false;
            }
            uint8 Buffer[64 * 1024];
            zip_int64_t BytesRead = 0;
            bool bWriteOk = true;
            while ((BytesRead = zip_fread(Input, Buffer, sizeof(Buffer))) > 0)
            {
                if (!Output->Write(Buffer, BytesRead))
                {
                    bWriteOk = false;
                    break;
                }
            }
            zip_fclose(Input);
            if (!bWriteOk || BytesRead < 0)
            {
                OutError = FString::Printf(TEXT("Failed while writing extracted llama.cpp file: %s"), *Entry);
                return false;
            }
        }

        if (!HasRuntimeInventory(StagingDir, Backend))
        {
            OutError = FString::Printf(TEXT("Extracted packaged llama.cpp runtime is incomplete: %s"), *ArchivePath);
            return false;
        }

        const FString RollbackDir = TargetDir + TEXT(".rollback");
        IFileManager::Get().DeleteDirectory(*RollbackDir, false, true);
        if (IFileManager::Get().DirectoryExists(*TargetDir)
            && !IFileManager::Get().Move(*RollbackDir, *TargetDir, true, false, false, true))
        {
            OutError = TEXT("Existing llama.cpp runtime directory could not be replaced.");
            return false;
        }
        if (!IFileManager::Get().Move(*TargetDir, *StagingDir, true, false, false, true))
        {
            if (IFileManager::Get().DirectoryExists(*RollbackDir))
            {
                IFileManager::Get().Move(*TargetDir, *RollbackDir, true, false, false, true);
            }
            OutError = TEXT("Extracted llama.cpp runtime could not be published atomically.");
            return false;
        }
        IFileManager::Get().DeleteDirectory(*RollbackDir, false, true);
        OutDirectory = TargetDir;
        return true;
    }
}
