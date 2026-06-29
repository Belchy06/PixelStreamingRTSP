#pragma once

#include "CoreMinimal.h"
#include "UtilsRTP.h"

namespace UE::PixelStreamingRTSP
{
	// Builds an SDP session description from the cached codec parameter sets, returned by the
	// RTSP server in response to DESCRIBE. Returns false (and an empty string) until the video
	// parameter sets are known, so the server can answer 503 until the first keyframe.
	bool BuildSdp(const FParameterSets& Params, const FString& SessionName, FString& OutSdp);
} // namespace UE::PixelStreamingRTSP
