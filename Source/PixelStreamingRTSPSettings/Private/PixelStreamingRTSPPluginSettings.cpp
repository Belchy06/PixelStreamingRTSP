// Copyright Epic Games, Inc. All Rights Reserved.

#include "PixelStreamingRTSPPluginSettings.h"

TAutoConsoleVariable<FString> UPixelStreamingRTSPPluginSettings::CVarAudioCodec(
	TEXT("PixelStreamingRTSP.AudioCodec"),
	TEXT("AAC"),
	TEXT("Audio codec for the outgoing RTSP stream. Supported values are: `AAC` or `Opus`."),
	ECVF_Default);

TArray<FString> UPixelStreamingRTSPPluginSettings::GetAudioCodecOptions()
{
	return {
		StaticEnum<EAudioCodec>()->GetNameStringByValue((int64)EAudioCodec::AAC),
		StaticEnum<EAudioCodec>()->GetNameStringByValue((int64)EAudioCodec::Opus)
	};
}

FName UPixelStreamingRTSPPluginSettings::GetCategoryName() const
{
	return TEXT("Plugins");
}

#if WITH_EDITOR
FText UPixelStreamingRTSPPluginSettings::GetSectionText() const
{
	return NSLOCTEXT("PixelStreamingRTSP", "PixelStreamingRTSPSettingsSection", "PixelStreamingRTSP");
}

void UPixelStreamingRTSPPluginSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property
		&& PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UPixelStreamingRTSPPluginSettings, AudioCodec))
	{
		CVarAudioCodec->Set(*AudioCodec, ECVF_SetByProjectSetting);
	}
}
#endif

void UPixelStreamingRTSPPluginSettings::PostInitProperties()
{
	Super::PostInitProperties();

	// Seed the CVar from the config-loaded property so runtime code can read the value from the CVar.
	CVarAudioCodec->Set(*AudioCodec, ECVF_SetByProjectSetting);
}
