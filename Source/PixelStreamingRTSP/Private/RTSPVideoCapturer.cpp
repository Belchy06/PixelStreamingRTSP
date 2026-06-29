#include "RTSPVideoCapturer.h"

#include "RTSPVideoBufferMultiFormat.h"
#include "PixelStreaming2PluginSettings.h"

namespace UE::PixelStreamingRTSP
{
	TSharedPtr<FRTSPVideoCapturer> FRTSPVideoCapturer::Create(bool bInIsSRGB)
	{
		TSharedPtr<FRTSPVideoCapturer> VideoCapturer = TSharedPtr<FRTSPVideoCapturer>(new FRTSPVideoCapturer(bInIsSRGB));

		if (UPixelStreaming2PluginSettings::FDelegates* Delegates = UPixelStreaming2PluginSettings::Delegates())
		{
			Delegates->OnSimulcastEnabledChanged.AddSP(VideoCapturer.ToSharedRef(), &FRTSPVideoCapturer::OnSimulcastEnabledChanged);
			Delegates->OnCaptureUseFenceChanged.AddSP(VideoCapturer.ToSharedRef(), &FRTSPVideoCapturer::OnCaptureUseFenceChanged);
			Delegates->OnUseMediaCaptureChanged.AddSP(VideoCapturer.ToSharedRef(), &FRTSPVideoCapturer::OnUseMediaCaptureChanged);
		}
		return VideoCapturer;
	}

	FRTSPVideoCapturer::FRTSPVideoCapturer(bool bIsSRGB)
		: FVideoCapturer(bIsSRGB)
	{
		CreateFrameCapturer();
	}
} // namespace UE::PixelStreamingRTSP
