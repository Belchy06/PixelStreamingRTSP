#pragma once

#include "IPixelCaptureOutputFrame.h"
#include "PixelCaptureBufferFormat.h"
#include "RTSPVideoCapturer.h"

namespace UE::PixelStreamingRTSP
{
	class FRTSPVideoBufferMultiFormat
	{
	public:
		FRTSPVideoBufferMultiFormat(TSharedPtr<FRTSPVideoCapturer> Capturer);

		TSharedPtr<IPixelCaptureOutputFrame> RequestFormat(int32 Format);

	private:
		TSharedPtr<FRTSPVideoCapturer> Capturer;
	};
} // namespace UE::PixelStreamingRTSP
