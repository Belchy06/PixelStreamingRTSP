#include "SDP.h"

#include "Misc/Base64.h"

namespace UE::PixelStreamingRTSP
{
	namespace
	{
		FString Base64(const TArray<uint8>& Bytes)
		{
			return FBase64::Encode(Bytes.GetData(), Bytes.Num());
		}

		FString HexBytes(const uint8* Data, int32 Count)
		{
			FString Result;
			for (int32 i = 0; i < Count; ++i)
			{
				Result += FString::Printf(TEXT("%02x"), Data[i]);
			}
			return Result;
		}

		FString H264Video(const FParameterSets& Params)
		{
			// profile-level-id is the 3 bytes following the SPS NAL header byte (profile_idc,
			// constraint flags, level_idc).
			FString ProfileLevelId = TEXT("42e01f"); // sensible Baseline 3.1 fallback
			if (Params.SPS.Num() >= 4)
			{
				ProfileLevelId = HexBytes(Params.SPS.GetData() + 1, 3);
			}

			FString Media;
			Media += FString::Printf(TEXT("m=video 0 RTP/AVP %d\r\n"), VIDEO_PAYLOAD_TYPE);
			Media += FString::Printf(TEXT("a=rtpmap:%d H264/%u\r\n"), VIDEO_PAYLOAD_TYPE, VIDEO_CLOCK_RATE);
			Media += FString::Printf(TEXT("a=fmtp:%d packetization-mode=1;profile-level-id=%s;sprop-parameter-sets=%s,%s\r\n"),
				VIDEO_PAYLOAD_TYPE, *ProfileLevelId, *Base64(Params.SPS), *Base64(Params.PPS));
			Media += FString::Printf(TEXT("a=control:trackID=%d\r\n"), VIDEO_TRACK_ID);
			return Media;
		}

		FString H265Video(const FParameterSets& Params)
		{
			FString Media;
			Media += FString::Printf(TEXT("m=video 0 RTP/AVP %d\r\n"), VIDEO_PAYLOAD_TYPE);
			Media += FString::Printf(TEXT("a=rtpmap:%d H265/%u\r\n"), VIDEO_PAYLOAD_TYPE, VIDEO_CLOCK_RATE);
			Media += FString::Printf(TEXT("a=fmtp:%d sprop-vps=%s;sprop-sps=%s;sprop-pps=%s\r\n"),
				VIDEO_PAYLOAD_TYPE, *Base64(Params.VPS), *Base64(Params.SPS), *Base64(Params.PPS));
			Media += FString::Printf(TEXT("a=control:trackID=%d\r\n"), VIDEO_TRACK_ID);
			return Media;
		}

		FString VpxVideo(const FParameterSets& Params)
		{
			// VP8/VP9 carry no out-of-band parameter sets, so the media block is just the rtpmap.
			const TCHAR* Name = (Params.VideoCodec == EVideoCodec::VP9) ? TEXT("VP9") : TEXT("VP8");
			FString		 Media;
			Media += FString::Printf(TEXT("m=video 0 RTP/AVP %d\r\n"), VIDEO_PAYLOAD_TYPE);
			Media += FString::Printf(TEXT("a=rtpmap:%d %s/%u\r\n"), VIDEO_PAYLOAD_TYPE, Name, VIDEO_CLOCK_RATE);
			Media += FString::Printf(TEXT("a=control:trackID=%d\r\n"), VIDEO_TRACK_ID);
			return Media;
		}

		// Returns true once the video parameter sets needed for this codec's SDP are available.
		bool HasVideoForSdp(const FParameterSets& Params)
		{
			if (!Params.bHasVideo)
			{
				return false;
			}
			switch (Params.VideoCodec)
			{
				case EVideoCodec::H264:
					return Params.SPS.Num() > 0 && Params.PPS.Num() > 0;
				case EVideoCodec::H265:
					return Params.VPS.Num() > 0 && Params.SPS.Num() > 0 && Params.PPS.Num() > 0;
				case EVideoCodec::VP8:
				case EVideoCodec::VP9:
					return true; // no parameter sets required
				default:
					return false;
			}
		}

		FString AacAudio(const FParameterSets& Params)
		{
			FString Media;
			Media += FString::Printf(TEXT("m=audio 0 RTP/AVP %d\r\n"), AUDIO_PAYLOAD_TYPE);
			Media += FString::Printf(TEXT("a=rtpmap:%d mpeg4-generic/%d/%d\r\n"), AUDIO_PAYLOAD_TYPE, Params.AudioSampleRate, Params.AudioChannels);
			Media += FString::Printf(TEXT("a=fmtp:%d streamtype=5;profile-level-id=1;mode=AAC-hbr;sizelength=13;indexlength=3;indexdeltalength=3;config=%s\r\n"),
				AUDIO_PAYLOAD_TYPE, *HexBytes(Params.AudioConfig, 2));
			Media += FString::Printf(TEXT("a=control:trackID=%d\r\n"), AUDIO_TRACK_ID);
			return Media;
		}

		FString OpusAudio(const FParameterSets& Params)
		{
			// RFC 7587: Opus is always signalled at a 48 kHz clock rate with an encoding-parameter
			// channel count of 2, regardless of the actual channel count; stereo is conveyed via the
			// sprop-stereo fmtp parameter. In-band FEC is enabled to match the encoder defaults.
			const int32 SpropStereo = (Params.AudioChannels >= 2) ? 1 : 0;

			FString Media;
			Media += FString::Printf(TEXT("m=audio 0 RTP/AVP %d\r\n"), AUDIO_PAYLOAD_TYPE);
			Media += FString::Printf(TEXT("a=rtpmap:%d opus/48000/2\r\n"), AUDIO_PAYLOAD_TYPE);
			Media += FString::Printf(TEXT("a=fmtp:%d useinbandfec=1;sprop-stereo=%d\r\n"), AUDIO_PAYLOAD_TYPE, SpropStereo);
			Media += FString::Printf(TEXT("a=control:trackID=%d\r\n"), AUDIO_TRACK_ID);
			return Media;
		}
	} // namespace

	bool BuildSdp(const FParameterSets& Params, const FString& SessionName, FString& OutSdp)
	{
		if (!HasVideoForSdp(Params))
		{
			OutSdp.Empty();
			return false;
		}

		FString Sdp;
		Sdp += TEXT("v=0\r\n");
		Sdp += TEXT("o=- 0 0 IN IP4 0.0.0.0\r\n");
		Sdp += FString::Printf(TEXT("s=%s\r\n"), *SessionName);
		Sdp += TEXT("c=IN IP4 0.0.0.0\r\n");
		Sdp += TEXT("t=0 0\r\n");
		Sdp += TEXT("a=control:*\r\n");

		switch (Params.VideoCodec)
		{
			case EVideoCodec::H265:
				Sdp += H265Video(Params);
				break;
			case EVideoCodec::VP8:
			case EVideoCodec::VP9:
				Sdp += VpxVideo(Params);
				break;
			case EVideoCodec::H264:
			default:
				Sdp += H264Video(Params);
				break;
		}

		if (Params.bHasAudio)
		{
			Sdp += (Params.AudioCodec == EAudioCodec::Opus) ? OpusAudio(Params) : AacAudio(Params);
		}

		OutSdp = Sdp;
		return true;
	}
} // namespace UE::PixelStreamingRTSP
