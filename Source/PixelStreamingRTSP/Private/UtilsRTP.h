#pragma once

#include "CoreMinimal.h"
#include "Audio/AudioConfig.h" // EAudioCodec
#include "Video/VideoConfig.h"

namespace UE::PixelStreamingRTSP
{
	// RTP/RTCP wire constants. Video and audio are independent RTP streams, each with its own
	// SSRC, sequence-number space and payload type. Payload types are dynamic (96-127).
	inline constexpr uint8	RTP_VERSION = 2;
	inline constexpr uint8	VIDEO_PAYLOAD_TYPE = 96;
	inline constexpr uint8	AUDIO_PAYLOAD_TYPE = 97;
	inline constexpr uint32 VIDEO_SSRC = 0x1A2B3C4Du;
	inline constexpr uint32 AUDIO_SSRC = 0x5E6F7A8Bu;
	inline constexpr uint32 VIDEO_CLOCK_RATE = 90000u;

	// Track ids used in the SDP a=control attributes and matched against SETUP request URLs.
	inline constexpr int32 VIDEO_TRACK_ID = 0;
	inline constexpr int32 AUDIO_TRACK_ID = 1;

	// Max RTP payload (after the 12-byte header) before we fragment. Conservative to stay under
	// a 1500-byte Ethernet MTU once IP/UDP headers are accounted for.
	inline constexpr int32 RTP_MAX_PAYLOAD = 1400;

	enum class EMediaPacketType : uint8
	{
		VideoRtp,
		VideoRtcp,
		AudioRtp,
		AudioRtcp,
		ParamsUpdate
	};

	// Cached out-of-band codec configuration, produced on the encode threads and consumed by the
	// RTSP server when building the SDP (DESCRIBE). For H.264 only SPS/PPS are populated; for
	// H.265 VPS/SPS/PPS are populated. The byte arrays are raw NAL units (with their NAL header,
	// no Annex-B start code).
	struct FParameterSets
	{
		EVideoCodec	  VideoCodec = EVideoCodec::H264;
		bool		  bHasVideo = false;
		TArray<uint8> VPS;
		TArray<uint8> SPS;
		TArray<uint8> PPS;

		bool		bHasAudio = false;
		EAudioCodec AudioCodec = EAudioCodec::AAC;
		int32		AudioSampleRate = 48000;
		int32		AudioChannels = 2;
		uint8		AudioConfig[2] = { 0, 0 }; // AAC AudioSpecificConfig (AAC-LC is 2 bytes); unused for Opus
	};

	// One unit of work fanned out from the streamer to every playing RTSP session. RTP/RTCP
	// payloads carry the fully-formed packet bytes (already shared across clients via a single
	// SSRC). ParamsUpdate carries a refreshed FParameterSets for the server's SDP.
	struct FMediaPacket
	{
		EMediaPacketType			 Type;
		TArray<uint8>				 Data;
		TSharedPtr<FParameterSets>	 Params;
	};

	// AAC sample rate -> MPEG-4 sampling frequency index (used for the AudioSpecificConfig and
	// the SDP config= field).
	inline static const TMap<int32, uint8> SampleRateToMpeg4Index = {
		{ 96000, 0 }, { 88200, 1 }, { 64000, 2 }, { 48000, 3 }, { 44100, 4 }, { 32000, 5 },
		{ 24000, 6 }, { 22050, 7 }, { 16000, 8 }, { 12000, 9 }, { 11025, 10 }, { 8000, 11 },
		{ 7350, 12 }
	};

	// --- Big-endian append helpers -------------------------------------------------------------

	inline void AppendU8(TArray<uint8>& Out, uint8 Value)
	{
		Out.Add(Value);
	}

	inline void AppendU16(TArray<uint8>& Out, uint16 Value)
	{
		Out.Add(static_cast<uint8>(Value >> 8));
		Out.Add(static_cast<uint8>(Value));
	}

	inline void AppendU32(TArray<uint8>& Out, uint32 Value)
	{
		Out.Add(static_cast<uint8>(Value >> 24));
		Out.Add(static_cast<uint8>(Value >> 16));
		Out.Add(static_cast<uint8>(Value >> 8));
		Out.Add(static_cast<uint8>(Value));
	}

	// Writes a 12-byte RTP header to Out.
	inline void WriteRtpHeader(TArray<uint8>& Out, uint8 PayloadType, bool bMarker, uint16 SequenceNumber, uint32 Timestamp, uint32 Ssrc)
	{
		AppendU8(Out, static_cast<uint8>(RTP_VERSION << 6)); // V=2, P=0, X=0, CC=0
		AppendU8(Out, static_cast<uint8>((bMarker ? 0x80 : 0x00) | (PayloadType & 0x7F)));
		AppendU16(Out, SequenceNumber);
		AppendU32(Out, Timestamp);
		AppendU32(Out, Ssrc);
	}

	// Converts a monotonic seconds value (e.g. FPlatformTime::Seconds()) to a 64-bit NTP
	// timestamp. The epoch is arbitrary but consistent between the audio and video sender
	// reports, which is what receivers need to lip-sync the two streams.
	inline uint64 SecondsToNtp(double Seconds)
	{
		const uint64 WholeSeconds = static_cast<uint64>(Seconds);
		const double Fraction = Seconds - static_cast<double>(WholeSeconds);
		const uint32 NtpSeconds = static_cast<uint32>(WholeSeconds + 2208988800ull); // 1900->1970 offset
		const uint32 NtpFraction = static_cast<uint32>(Fraction * 4294967296.0);
		return (static_cast<uint64>(NtpSeconds) << 32) | NtpFraction;
	}

	// Builds an RTCP Sender Report (no report blocks) for one stream.
	inline TArray<uint8> BuildSenderReport(uint32 Ssrc, uint64 NtpTimestamp, uint32 RtpTimestamp, uint32 PacketCount, uint32 OctetCount)
	{
		TArray<uint8> Out;
		Out.Reserve(28);
		AppendU8(Out, static_cast<uint8>(RTP_VERSION << 6)); // V=2, P=0, RC=0
		AppendU8(Out, 200);									 // PT=200 (SR)
		AppendU16(Out, 6);									 // length in 32-bit words minus one (28 bytes)
		AppendU32(Out, Ssrc);
		AppendU32(Out, static_cast<uint32>(NtpTimestamp >> 32));
		AppendU32(Out, static_cast<uint32>(NtpTimestamp & 0xFFFFFFFFull));
		AppendU32(Out, RtpTimestamp);
		AppendU32(Out, PacketCount);
		AppendU32(Out, OctetCount);
		return Out;
	}
} // namespace UE::PixelStreamingRTSP
