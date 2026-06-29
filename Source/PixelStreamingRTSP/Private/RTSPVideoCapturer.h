#pragma once

#include "VideoCapturer.h"

namespace UE::PixelStreamingRTSP
{
	using namespace UE::PixelStreaming2;

	class FRTSPVideoCapturer : public FVideoCapturer
	{
	public:
		static TSharedPtr<FRTSPVideoCapturer> Create(bool bIsSRGB = false);
		virtual ~FRTSPVideoCapturer() = default;

	private:
		FRTSPVideoCapturer(bool bIsSRGB);
	};
} // namespace UE::PixelStreamingRTSP
