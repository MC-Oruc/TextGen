#include "TextGen/TextGenServerLease.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "Misc/AutomationTest.h"
#include "TextGen/TextGenLocalServiceSubsystem.h"
#include "Engine/Engine.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextGenServerOwnershipTest, "SoC.Editor.TextGen.Runtime.ServerOwnership",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextGenServerOwnershipTest::RunTest(const FString&)
{
    const FString Name = FString::Printf(TEXT("Global\\TextGen.Test.%s"), *FGuid::NewGuid().ToString());
    FString Error;
    FTextGenServerLease Second;
    {
        FTextGenServerLease First;
        TestTrue(TEXT("Acquire"), First.Reserve(*Name, Error));
        TestTrue(TEXT("Same owner can reconcile"), First.Reserve(*Name, Error));
        TestFalse(TEXT("Another owner cannot launch"), Second.Reserve(*Name, Error));
    }
    TestTrue(TEXT("Release permits handover"), Second.Reserve(*Name, Error));
    // A competing engine may already hold the production reservation. Either way
    // the service must refuse before probing an executable or modifying a preset.
    FTextGenServerLease Blocker;
    Blocker.Reserve(TEXT("Global\\TextGen.ManagedLocalServer"), Error);
    auto* Service = NewObject<UTextGenLocalServiceSubsystem>(GEngine);
    FTextGenLlamacppConfig Config;
    Config.bManagedDisabled = false;
    Config.RuntimeTag.Reset();
    TestFalse(TEXT("Service refuses competing start"), Service->StartManaged(Config, Error));
    TestTrue(TEXT("Ownership precedes device probe"), Error.Contains(TEXT("exclusive TextGen")));
    TestFalse(TEXT("Restart cannot bypass reservation"), Service->RestartManaged(Config, Error));
    TestTrue(TEXT("Restart reports ownership conflict"), Error.Contains(TEXT("exclusive TextGen")));
    bool Router = false, Worker = false;
    const auto Accept = [&](uint32 Owner, uint32 Pid, uint32 Parent)
    {
        return FTextGenServerLease::AcceptProcess(Owner, Pid, Parent, Router, Worker);
    };
    TestFalse(TEXT("Foreign server before launch"), Accept(0, 10, 5));
    TestFalse(TEXT("Unrelated parent"), Accept(10, 10, 0));
    TestTrue(TEXT("Worker can enumerate first"), Accept(10, 11, 10));
    TestTrue(TEXT("Owned router"), Accept(10, 10, FPlatformProcess::GetCurrentProcessId()));
    TestFalse(TEXT("Direct server launched externally"), Accept(10, 20, 5));
    TestFalse(TEXT("Second model worker"), Accept(10, 12, 10));
    return true;
}
#endif
