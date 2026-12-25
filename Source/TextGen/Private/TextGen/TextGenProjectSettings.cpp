#include "TextGen/TextGenProjectSettings.h"

UTextGenProjectSettings::UTextGenProjectSettings()
{
    DevelopmentDefaults.RuntimeTag = TEXT("v1.2.0");
    PackagedDefaults.RuntimeTag = TEXT("v1.2.0");
    DevelopmentDefaults.ContextSize = 12288;
    PackagedDefaults.ContextSize = 12288;
}
