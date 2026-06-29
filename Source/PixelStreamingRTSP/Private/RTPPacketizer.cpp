#include "RTPPacketizer.h"

#include "Logging.h"

namespace UE::PixelStreamingRTSP
{
	FRtpVideoPacketizer::FRtpVideoPacketizer(uint32 InSsrc, uint8 InPayloadType)
		: Ssrc(InSsrc)
		, PayloadType(InPayloadType)
	{
	}

	void FRtpVideoPacketizer::Emit(TArray<uint8>&& Rtp, int32 PayloadBytes, TArray<FMediaPacket>& Out)
	{
		++PacketCount;
		OctetCount += static_cast<uint32>(PayloadBytes);

		FMediaPacket Packet;
		Packet.Type = (PayloadType == VIDEO_PAYLOAD_TYPE) ? EMediaPacketType::VideoRtp : EMediaPacketType::AudioRtp;
		Packet.Data = MoveTemp(Rtp);
		Out.Add(MoveTemp(Packet));
	}

	void FRtpVideoPacketizer::PacketizeNal(EVideoCodec Codec, const uint8* NalData, int32 NalSize, uint32 RtpTimestamp, bool bIsLastNalInAu, TArray<FMediaPacket>& Out)
	{
		if (NalSize <= 0)
		{
			return;
		}

		switch (Codec)
		{
			case EVideoCodec::H264:
				EmitH264(NalData, NalSize, RtpTimestamp, bIsLastNalInAu, Out);
				break;
			case EVideoCodec::H265:
				EmitH265(NalData, NalSize, RtpTimestamp, bIsLastNalInAu, Out);
				break;
			default:
				break;
		}
	}

	void FRtpVideoPacketizer::PacketizeFrame(EVideoCodec Codec, const uint8* Data, int32 Size, uint32 RtpTimestamp, TArray<FMediaPacket>& Out)
	{
		if (Size <= 0)
		{
			return;
		}

		switch (Codec)
		{
			case EVideoCodec::VP8:
				EmitVP8(Data, Size, RtpTimestamp, Out);
				break;
			case EVideoCodec::VP9:
				EmitVP9(Data, Size, RtpTimestamp, Out);
				break;
			default:
				break;
		}
	}

	void FRtpVideoPacketizer::EmitVP8(const uint8* Data, int32 Size, uint32 RtpTimestamp, TArray<FMediaPacket>& Out)
	{
		// RFC 7741. We emit the minimal 1-byte payload descriptor: the S (start of partition) bit
		// is set on the first packet of the frame; PID and all extension fields are zero. The
		// frame bitstream is fragmented across packets at the MTU.
		int32		Offset = 0;
		int32		Remaining = Size;
		const int32 MaxFragment = RTP_MAX_PAYLOAD - 1; // 1-byte descriptor
		bool		bFirst = true;

		while (Remaining > 0)
		{
			const int32 FragmentSize = FMath::Min(MaxFragment, Remaining);
			const bool	bLast = (Remaining - FragmentSize) == 0;

			TArray<uint8> Rtp;
			WriteRtpHeader(Rtp, PayloadType, bLast, SequenceNumber++, RtpTimestamp, Ssrc);
			AppendU8(Rtp, bFirst ? 0x10 : 0x00); // descriptor: S bit on the first fragment
			Rtp.Append(Data + Offset, FragmentSize);
			Emit(MoveTemp(Rtp), 1 + FragmentSize, Out);

			Offset += FragmentSize;
			Remaining -= FragmentSize;
			bFirst = false;
		}
	}

	void FRtpVideoPacketizer::EmitVP9(const uint8* Data, int32 Size, uint32 RtpTimestamp, TArray<FMediaPacket>& Out)
	{
		// draft-ietf-payload-vp9. Minimal 1-byte payload descriptor (non-flexible, non-scalable):
		// the B (beginning of frame) bit is set on the first packet and the E (end of frame) bit
		// on the last. The frame bitstream is fragmented across packets at the MTU.
		int32		Offset = 0;
		int32		Remaining = Size;
		const int32 MaxFragment = RTP_MAX_PAYLOAD - 1; // 1-byte descriptor
		bool		bFirst = true;

		while (Remaining > 0)
		{
			const int32 FragmentSize = FMath::Min(MaxFragment, Remaining);
			const bool	bLast = (Remaining - FragmentSize) == 0;

			uint8 Descriptor = 0;
			if (bFirst)
			{
				Descriptor |= 0x08; // B (beginning of frame)
			}
			if (bLast)
			{
				Descriptor |= 0x04; // E (end of frame)
			}

			TArray<uint8> Rtp;
			WriteRtpHeader(Rtp, PayloadType, bLast, SequenceNumber++, RtpTimestamp, Ssrc);
			AppendU8(Rtp, Descriptor);
			Rtp.Append(Data + Offset, FragmentSize);
			Emit(MoveTemp(Rtp), 1 + FragmentSize, Out);

			Offset += FragmentSize;
			Remaining -= FragmentSize;
			bFirst = false;
		}
	}

	void FRtpVideoPacketizer::EmitH264(const uint8* NalData, int32 NalSize, uint32 RtpTimestamp, bool bIsLastNalInAu, TArray<FMediaPacket>& Out)
	{
		const uint8 NalHeader = NalData[0];
		const uint8 ForbiddenNri = NalHeader & 0xE0; // F (1 bit) + NRI (2 bits)
		const uint8 NalType = NalHeader & 0x1F;

		if (NalSize <= RTP_MAX_PAYLOAD)
		{
			// Single NAL unit packet: the whole NAL (header included) is the RTP payload.
			TArray<uint8> Rtp;
			WriteRtpHeader(Rtp, PayloadType, bIsLastNalInAu, SequenceNumber++, RtpTimestamp, Ssrc);
			Rtp.Append(NalData, NalSize);
			Emit(MoveTemp(Rtp), NalSize, Out);
			return;
		}

		// FU-A fragmentation. The 1-byte NAL header is not transmitted; its F/NRI go into the FU
		// indicator and its type goes into the FU header.
		const uint8* Payload = NalData + 1;
		int32		 Remaining = NalSize - 1;
		int32		 Offset = 0;
		const int32	 MaxFragment = RTP_MAX_PAYLOAD - 2; // FU indicator + FU header
		bool		 bFirst = true;

		while (Remaining > 0)
		{
			const int32 FragmentSize = FMath::Min(MaxFragment, Remaining);
			const bool	bLast = (Remaining - FragmentSize) == 0;

			TArray<uint8> Rtp;
			WriteRtpHeader(Rtp, PayloadType, bLast && bIsLastNalInAu, SequenceNumber++, RtpTimestamp, Ssrc);
			AppendU8(Rtp, ForbiddenNri | 28);								   // FU indicator (type 28)
			AppendU8(Rtp, (bFirst ? 0x80 : 0) | (bLast ? 0x40 : 0) | NalType); // FU header (S/E + type)
			Rtp.Append(Payload + Offset, FragmentSize);
			Emit(MoveTemp(Rtp), 2 + FragmentSize, Out);

			Offset += FragmentSize;
			Remaining -= FragmentSize;
			bFirst = false;
		}
	}

	void FRtpVideoPacketizer::EmitH265(const uint8* NalData, int32 NalSize, uint32 RtpTimestamp, bool bIsLastNalInAu, TArray<FMediaPacket>& Out)
	{
		// H.265 NAL header is 2 bytes: F(1) Type(6) LayerId(6) TID(3).
		const uint8 B0 = NalData[0];
		const uint8 B1 = NalData[1];
		const uint8 NalType = (B0 >> 1) & 0x3F;

		if (NalSize <= RTP_MAX_PAYLOAD)
		{
			TArray<uint8> Rtp;
			WriteRtpHeader(Rtp, PayloadType, bIsLastNalInAu, SequenceNumber++, RtpTimestamp, Ssrc);
			Rtp.Append(NalData, NalSize);
			Emit(MoveTemp(Rtp), NalSize, Out);
			return;
		}

		// FU fragmentation (RFC 7798 section 4.4.3). The 2-byte PayloadHdr mirrors the original
		// NAL header but with its type field set to 49 (FU); the original type goes in the FU
		// header. The original 2-byte NAL header is not transmitted.
		const uint8 PayloadHdr0 = (B0 & 0x81) | (49 << 1); // keep F bit + LayerId MSB, type=49
		const uint8 PayloadHdr1 = B1;

		const uint8* Payload = NalData + 2;
		int32		 Remaining = NalSize - 2;
		int32		 Offset = 0;
		const int32	 MaxFragment = RTP_MAX_PAYLOAD - 3; // 2-byte PayloadHdr + 1-byte FU header
		bool		 bFirst = true;

		while (Remaining > 0)
		{
			const int32 FragmentSize = FMath::Min(MaxFragment, Remaining);
			const bool	bLast = (Remaining - FragmentSize) == 0;

			TArray<uint8> Rtp;
			WriteRtpHeader(Rtp, PayloadType, bLast && bIsLastNalInAu, SequenceNumber++, RtpTimestamp, Ssrc);
			AppendU8(Rtp, PayloadHdr0);
			AppendU8(Rtp, PayloadHdr1);
			AppendU8(Rtp, (bFirst ? 0x80 : 0) | (bLast ? 0x40 : 0) | NalType); // FU header
			Rtp.Append(Payload + Offset, FragmentSize);
			Emit(MoveTemp(Rtp), 3 + FragmentSize, Out);

			Offset += FragmentSize;
			Remaining -= FragmentSize;
			bFirst = false;
		}
	}

	FRtpAudioPacketizer::FRtpAudioPacketizer(uint32 InSsrc, uint8 InPayloadType)
		: Ssrc(InSsrc)
		, PayloadType(InPayloadType)
	{
	}

	void FRtpAudioPacketizer::PacketizeAac(const uint8* Data, int32 Size, uint32 RtpTimestamp, TArray<FMediaPacket>& Out)
	{
		if (Size <= 0)
		{
			return;
		}

		if (Size + 4 > RTP_MAX_PAYLOAD)
		{
			// AAC frames are normally well under the MTU; interleaving across packets (RFC 3640
			// fragmentation) is not implemented. Drop oversized frames rather than emit a
			// malformed packet.
			UE_LOGFMT(LogPixelStreamingRTSP, Warning, "Dropping oversized AAC frame ({0} bytes) that exceeds a single RTP packet", Size);
			return;
		}

		TArray<uint8> Rtp;
		// Audio access units are complete, so the marker bit is always set.
		WriteRtpHeader(Rtp, PayloadType, true /* marker */, SequenceNumber++, RtpTimestamp, Ssrc);

		// AU Header Section: 16-bit AU-headers-length (in bits) followed by one 16-bit AU-header
		// carrying the 13-bit AU-size and a 3-bit AU-index (0 for the first/only AU).
		AppendU16(Rtp, 16);
		AppendU16(Rtp, static_cast<uint16>((Size & 0x1FFF) << 3));
		Rtp.Append(Data, Size);

		++PacketCount;
		OctetCount += static_cast<uint32>(4 + Size);

		FMediaPacket Packet;
		Packet.Type = EMediaPacketType::AudioRtp;
		Packet.Data = MoveTemp(Rtp);
		Out.Add(MoveTemp(Packet));
	}

	void FRtpAudioPacketizer::PacketizeOpus(const uint8* Data, int32 Size, uint32 RtpTimestamp, TArray<FMediaPacket>& Out)
	{
		if (Size <= 0)
		{
			return;
		}

		if (Size > RTP_MAX_PAYLOAD)
		{
			// Opus packets are far smaller than the MTU at realtime bitrates; RFC 7587 has no
			// fragmentation, so drop an oversized frame rather than emit a malformed packet.
			UE_LOGFMT(LogPixelStreamingRTSP, Warning, "Dropping oversized Opus frame ({0} bytes) that exceeds a single RTP packet", Size);
			return;
		}

		TArray<uint8> Rtp;
		// RFC 7587: one Opus packet per RTP packet, payload is the raw Opus packet with no AU header.
		// Audio access units are complete, so the marker bit is always set.
		WriteRtpHeader(Rtp, PayloadType, true /* marker */, SequenceNumber++, RtpTimestamp, Ssrc);
		Rtp.Append(Data, Size);

		++PacketCount;
		OctetCount += static_cast<uint32>(Size);

		FMediaPacket Packet;
		Packet.Type = EMediaPacketType::AudioRtp;
		Packet.Data = MoveTemp(Rtp);
		Out.Add(MoveTemp(Packet));
	}
} // namespace UE::PixelStreamingRTSP
