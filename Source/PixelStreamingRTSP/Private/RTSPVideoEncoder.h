#pragma once

#include "RTSPVideoBufferMultiFormat.h"
#include "Video/Encoders/Configs/VideoEncoderConfigAV1.h"
#include "Video/Encoders/Configs/VideoEncoderConfigH264.h"
#include "Video/Encoders/Configs/VideoEncoderConfigH265.h"
#include "Video/Encoders/Configs/VideoEncoderConfigVP8.h"
#include "Video/Encoders/Configs/VideoEncoderConfigVP9.h"
#include "Video/Resources/VideoResourceCPU.h"
#include "Video/Resources/VideoResourceRHI.h"
#include "Video/VideoConfig.h"
#include "Video/VideoEncoder.h"

namespace UE::PixelStreamingRTSP
{
	TSharedPtr<class IRTSPVideoEncoder> CreateVideoEncoder(EVideoCodec Codec);

	class IRTSPVideoEncoder
	{
	public:
		virtual ~IRTSPVideoEncoder() = default;

		virtual void Encode(TSharedPtr<FRTSPVideoBufferMultiFormat> Frame) = 0;

		DECLARE_TS_MULTICAST_DELEGATE_ThreeParams(FOnEncodedVideo, FVideoPacket&, int32, int32)
		FOnEncodedVideo OnEncodedVideo;
	};

	template <std::derived_from<FVideoResource> TVideoResource>
	class TRTSPVideoEncoder : public IRTSPVideoEncoder
	{
	public:
		TRTSPVideoEncoder(EVideoCodec Codec);
		virtual ~TRTSPVideoEncoder() = default;

		virtual void Encode(TSharedPtr<FRTSPVideoBufferMultiFormat> Frame) override;

	private:
		void UpdateConfig(uint32 Width, uint32 Height);

	private:
		TSharedPtr<TVideoEncoder<TVideoResource>> Encoder;

		EVideoCodec Codec;
	};
} // namespace UE::PixelStreamingRTSP
