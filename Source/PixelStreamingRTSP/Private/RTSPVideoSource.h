#pragma once

#include "RTSPVideoBufferMultiFormat.h"
#include "RTSPVideoCapturer.h"
#include "VideoSource.h"
#include "VideoSourceGroup.h"

namespace UE::PixelStreamingRTSP
{
	using namespace UE::PixelStreaming2;

	class FRTSPVideoSource : public FVideoSource
	{
	public:
		static TSharedPtr<FRTSPVideoSource> Create(TSharedPtr<FRTSPVideoCapturer> InVideoCapturer, TSharedPtr<FVideoSourceGroup> InVideoSourceGroup);
		virtual ~FRTSPVideoSource() = default;

		virtual void PushFrame() override;
		virtual void ForceKeyFrame() override;

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnFramePushed, TSharedPtr<FRTSPVideoBufferMultiFormat>);
		FOnFramePushed OnFramePushed;
	private:
		FRTSPVideoSource(TSharedPtr<FRTSPVideoCapturer> InVideoCapturer);

	private:
		TSharedPtr<FRTSPVideoCapturer> VideoCapturer;
	};
} // namespace UE::PixelStreamingRTSP
