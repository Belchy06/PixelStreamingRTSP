// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"

#include "Audio/AudioConfig.h" // EAudioCodec

#include "PixelStreamingRTSPPluginSettings.generated.h"

#define UE_API PIXELSTREAMINGRTSPSETTINGS_API

// Config loaded/saved to an .ini file.
// It is also exposed through the plugin settings page in editor.
//
// The RTSP server's port + mount point are parsed from the existing PixelStreaming2.ConnectionURL
// (e.g. rtsp://0.0.0.0:8554/live) and the video codec comes from PixelStreaming2.EncoderCodec, so
// only audio-specific settings live here.
UCLASS(MinimalAPI, config = Game, defaultconfig, meta = (DisplayName = "PixelStreamingRTSP"))
class UPixelStreamingRTSPPluginSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	// clang-format off
	static UE_API TAutoConsoleVariable<FString> CVarAudioCodec;
	UPROPERTY(config, EditAnywhere, Category = "PixelStreamingRTSP", meta = (
		DisplayName = "Audio Codec",
		ToolTip = "Audio codec used for the outgoing RTSP stream. Supported values are: `AAC` or `Opus`.",
		GetOptions = "GetAudioCodecOptions"
		))
	FString AudioCodec = StaticEnum<EAudioCodec>()->GetNameStringByValue((int64)EAudioCodec::AAC);
	// clang-format on

	UFUNCTION()
	static UE_API TArray<FString> GetAudioCodecOptions();

	// Begin UDeveloperSettings Interface
	UE_API virtual FName GetCategoryName() const override;

#if WITH_EDITOR
	UE_API virtual FText GetSectionText() const override;

	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	// End UDeveloperSettings Interface

	// Begin UObject Interface
	UE_API virtual void PostInitProperties() override;
	// End UObject Interface
};

#undef UE_API
