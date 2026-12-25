#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "TextGen/TextGenTypes.h"
#include "TextGenProjectSettings.generated.h"

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "TextGen"))
class TEXTGEN_API UTextGenProjectSettings final : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    UTextGenProjectSettings();

    virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

    UPROPERTY(Config, EditAnywhere, Category = "Development")
    FTextGenLlamacppConfig DevelopmentDefaults;

    UPROPERTY(Config, EditAnywhere, Category = "Packaged Game")
    FTextGenLlamacppConfig PackagedDefaults;

    UPROPERTY(Config, EditAnywhere, Category = "Development")
    ETextGenManagedLifecycleMode DefaultEditorLifecycle = ETextGenManagedLifecycleMode::PrewarmToStandby;

    UPROPERTY(Config, EditAnywhere, Category = "Packaged Game")
    ETextGenPackagedStartupPolicy PackagedStartupPolicy = ETextGenPackagedStartupPolicy::PrewarmToStandby;

    /** Seconds of inactivity after an interactive session ends before unloading the model into Standby (0 = disabled). */
    UPROPERTY(Config, EditAnywhere, Category = "Managed Process", meta = (ClampMin = "0.0", ClampMax = "3600.0"))
    float IdleUnloadTimeoutSeconds = 20.0f;

    UPROPERTY(Config, EditAnywhere, Category = "Conversation Cache")
    FString DefaultCacheDirectory = TEXT("Content/TextGen/ConversationCaches");
};
