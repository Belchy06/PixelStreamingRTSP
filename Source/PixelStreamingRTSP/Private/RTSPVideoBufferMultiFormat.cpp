#include "RTSPVideoBufferMultiFormat.h"

namespace UE::PixelStreamingRTSP
{
	FRTSPVideoBufferMultiFormat::FRTSPVideoBufferMultiFormat(TSharedPtr<FRTSPVideoCapturer> Capturer)
		: Capturer(Capturer)
	{
	}

	TSharedPtr<IPixelCaptureOutputFrame> FRTSPVideoBufferMultiFormat::RequestFormat(int32 Format)
	{
		return Capturer->RequestFormat(Format);
	}
} // namespace UE::PixelStreamingRTSP
