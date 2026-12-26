#include "TextGen/TextGenLocalServiceSubsystem.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectThreadContext.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextGenPostLoadNotifications, "SoC.Editor.TextGen.Runtime.PostLoadNotifications",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextGenPostLoadNotifications::RunTest(const FString&)
{
    auto* Service = NewObject<UTextGenLocalServiceSubsystem>(GEngine);
    {
        TGuardValue<bool> DuringLoad(FUObjectThreadContext::Get().IsRoutingPostLoad, true);
        Service->SetState(ETextGenLocalServiceState::Starting);
        Service->SetState(ETextGenLocalServiceState::Standby);
        TestTrue(TEXT("Delivery remains queued during loading"), Service->FlushStateNotifications(0.f));
    }
    TestTrue(TEXT("Native state already updated"), Service->GetState() == ETextGenLocalServiceState::Standby);
    TestEqual(TEXT("Both notifications queued"), Service->PendingNotifications.Num(), 2);
    FTSTicker::RemoveTicker(Service->StateNotificationTicker);
    TestFalse(TEXT("No work remains after dispatch"), Service->FlushStateNotifications(0.f));
    TestTrue(TEXT("Queue drained"), Service->PendingNotifications.IsEmpty() && !Service->StateNotificationTicker.IsValid());
    return true;
}
#endif
