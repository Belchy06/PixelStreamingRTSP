#include "RTSPVideoSource.h"

#include "PixelCaptureBufferFormat.h"

namespace UE::PixelStreamingRTSP
{
	TSharedPtr<FRTSPVideoSource> FRTSPVideoSource::Create(TSharedPtr<FRTSPVideoCapturer> InVideoCapturer, TSharedPtr<FVideoSourceGroup> InVideoSourceGroup)
	{
		TSharedPtr<FRTSPVideoSource> VideoSource = TSharedPtr<FRTSPVideoSource>(new FRTSPVideoSource(InVideoCapturer));

		InVideoSourceGroup->AddVideoSource(VideoSource);

		return VideoSource;
	}

	FRTSPVideoSource::FRTSPVideoSource(TSharedPtr<FRTSPVideoCapturer> InVideoCapturer)
		: VideoCapturer(InVideoCapturer)
	{
	}

	void FRTSPVideoSource::PushFrame()
	{
		OnFramePushed.Broadcast(MakeShared<FRTSPVideoBufferMultiFormat>(VideoCapturer));
	}

	void FRTSPVideoSource::ForceKeyFrame()
	{
	}
} // namespace UE::PixelStreamingRTSP
