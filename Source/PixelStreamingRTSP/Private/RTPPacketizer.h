#pragma once

#include "CoreMinimal.h"
#include "UtilsRTP.h"
#include "Video/VideoConfig.h"

namespace UE::PixelStreamingRTSP
{
	// Fragments H.264 / H.265 NAL units into RTP packets (RFC 6184 / RFC 7798). NALs that fit in
	// one packet are sent as single-NAL units; larger ones are split with FU-A (H.264) / FU
	// (H.265) fragmentation. Maintains its own sequence-number space and RTP/RTCP counters.
	class FRtpVideoPacketizer
	{
	public:
		FRtpVideoPacketizer(uint32 InSsrc, uint8 InPayloadType);

		// Appends one or more RTP packets for a single NAL unit (NalData[0..] starts at the NAL
		// header: 1 byte for H.264, 2 bytes for H.265). The RTP marker bit is set on the final
		// packet emitted for the final NAL of an access unit (bIsLastNalInAu). Used for H.264/H.265.
		void PacketizeNal(EVideoCodec Codec, const uint8* NalData, int32 NalSize, uint32 RtpTimestamp, bool bIsLastNalInAu, TArray<FMediaPacket>& Out);

		// Appends RTP packets for a whole encoded frame bitstream (VP8/VP9 have no NAL structure).
		// The frame is fragmented at the MTU; the marker bit is set on the last packet. Used for
		// VP8 (RFC 7741) and VP9 (draft-ietf-payload-vp9).
		void PacketizeFrame(EVideoCodec Codec, const uint8* Data, int32 Size, uint32 RtpTimestamp, TArray<FMediaPacket>& Out);

		uint32 GetSsrc() const { return Ssrc; }
		uint32 GetPacketCount() const { return PacketCount; }
		uint32 GetOctetCount() const { return OctetCount; }

	private:
		void EmitH264(const uint8* NalData, int32 NalSize, uint32 RtpTimestamp, bool bIsLastNalInAu, TArray<FMediaPacket>& Out);
		void EmitH265(const uint8* NalData, int32 NalSize, uint32 RtpTimestamp, bool bIsLastNalInAu, TArray<FMediaPacket>& Out);
		void EmitVP8(const uint8* Data, int32 Size, uint32 RtpTimestamp, TArray<FMediaPacket>& Out);
		void EmitVP9(const uint8* Data, int32 Size, uint32 RtpTimestamp, TArray<FMediaPacket>& Out);
		void Emit(TArray<uint8>&& Rtp, int32 PayloadBytes, TArray<FMediaPacket>& Out);

		uint32 Ssrc;
		uint8  PayloadType;
		uint16 SequenceNumber = 0;
		uint32 PacketCount = 0;
		uint32 OctetCount = 0;
	};

	// Packetizes encoded audio access units as RTP. AAC uses RFC 3640 mpeg4-generic (AAC-hbr) with a
	// 4-byte AU-header section; Opus uses RFC 7587 where the RTP payload is the raw Opus packet. One
	// frame per RTP packet with the marker bit set.
	class FRtpAudioPacketizer
	{
	public:
		FRtpAudioPacketizer(uint32 InSsrc, uint8 InPayloadType);

		void PacketizeAac(const uint8* Data, int32 Size, uint32 RtpTimestamp, TArray<FMediaPacket>& Out);

		// RFC 7587: the RTP payload is the Opus packet itself, with no payload descriptor or AU header.
		void PacketizeOpus(const uint8* Data, int32 Size, uint32 RtpTimestamp, TArray<FMediaPacket>& Out);

		uint32 GetSsrc() const { return Ssrc; }
		uint32 GetPacketCount() const { return PacketCount; }
		uint32 GetOctetCount() const { return OctetCount; }

	private:
		uint32 Ssrc;
		uint8  PayloadType;
		uint16 SequenceNumber = 0;
		uint32 PacketCount = 0;
		uint32 OctetCount = 0;
	};
} // namespace UE::PixelStreamingRTSP
