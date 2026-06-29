#include "Streamer.h"

#include "Logging.h"
#include "PixelStreaming2PluginSettings.h"
#include "VideoProducerBackBuffer.h"
#include "Video/CodecUtils/CodecUtilsH264.h"
#include "Video/CodecUtils/CodecUtilsH265.h"

namespace UE::PixelStreamingRTSP
{
	static const FString RTSPStreamType = TEXT("RTSP");

	FRTSPStreamer::FRTSPStreamer(const FString& InStreamerId)
		: StreamerId(InStreamerId)
		, bIsStreaming(false)
		, VideoCapturer(FRTSPVideoCapturer::Create())
		, VideoSourceGroup(UE::PixelStreaming2::FVideoSourceGroup::Create(VideoCapturer))
		, VideoSource(FRTSPVideoSource::Create(VideoCapturer, VideoSourceGroup))
		, AudioCapturer(FAudioCapturer::Create<FRTSPAudioCapturer>())
	{
		// Unlike the RTMP plugin (which only carries H.264), RTSP/RTP can carry H.265, VP8 and VP9
		// too, so we honor the Pixel Streaming encoder codec CVar — clamped to the codecs we
		// packetize (H.264, H.265, VP8, VP9). AV1/Undefined fall back to H.264.
		const EVideoCodec Requested = UE::PixelStreaming2::GetEnumFromCVar<EVideoCodec>(UPixelStreaming2PluginSettings::CVarEncoderCodec);
		switch (Requested)
		{
			case EVideoCodec::H264:
			case EVideoCodec::H265:
			case EVideoCodec::VP8:
			case EVideoCodec::VP9:
				SelectedCodec = Requested;
				break;
			default:
				SelectedCodec = EVideoCodec::H264;
				UE_LOGFMT(LogPixelStreamingRTSP, Warning, "RTSP supports H264/H265/VP8/VP9; requested codec is unsupported, falling back to H264");
				break;
		}

		VideoEncoder = CreateVideoEncoder(SelectedCodec);
		AudioEncoder = CreateAudioEncoder();

		ParamCache.VideoCodec = SelectedCodec;
	}

	FRTSPStreamer::~FRTSPStreamer()
	{
		StopStreaming();
	}

	void FRTSPStreamer::Initialize()
	{
		TSharedPtr<FRTSPStreamer> Streamer = AsShared();
		VideoSource->OnFramePushed.AddSP(Streamer.ToSharedRef(), &FRTSPStreamer::OnFramePushed);
		VideoEncoder->OnEncodedVideo.AddSP(Streamer.ToSharedRef(), &FRTSPStreamer::OnEncodedVideo);

		AudioCapturer->OnAudioBuffer.AddSP(Streamer.ToSharedRef(), &FRTSPStreamer::OnAudioBuffer);
		AudioEncoder->OnEncodedAudio.AddSP(Streamer.ToSharedRef(), &FRTSPStreamer::OnEncodedAudio);
	}

	void FRTSPStreamer::SetStreamFPS(int32 InFramesPerSecond)
	{
		VideoSourceGroup->SetFPS(InFramesPerSecond);
	}

	int32 FRTSPStreamer::GetStreamFPS()
	{
		return VideoSourceGroup->GetFPS();
	}

	void FRTSPStreamer::SetCoupleFramerate(bool bCouple)
	{
		VideoSourceGroup->SetDecoupleFramerate(!bCouple);
	}

	void FRTSPStreamer::SetVideoProducer(TSharedPtr<IPixelStreaming2VideoProducer> Producer)
	{
		VideoCapturer->SetVideoProducer(Producer);
	}

	TWeakPtr<IPixelStreaming2VideoProducer> FRTSPStreamer::GetVideoProducer()
	{
		return VideoCapturer->GetVideoProducer();
	}

	void FRTSPStreamer::AddAudioProducer(TSharedPtr<IPixelStreaming2AudioProducer> AudioProducer)
	{
		{
			FScopeLock Lock(&CustomAudioProducersCS);
			CustomAudioProducers.Add(AudioProducer);
		}

		if (!AudioCapturer)
		{
			return;
		}

		AudioCapturer->AddAudioProducer(AudioProducer);
	}

	void FRTSPStreamer::RemoveAudioProducer(TSharedPtr<IPixelStreaming2AudioProducer> AudioProducer)
	{
		{
			FScopeLock Lock(&CustomAudioProducersCS);
			if (CustomAudioProducers.Contains(AudioProducer))
			{
				CustomAudioProducers.Remove(AudioProducer);
			}
		}

		if (!AudioCapturer)
		{
			return;
		}

		AudioCapturer->RemoveAudioProducer(AudioProducer);
	}

	TArray<TWeakPtr<IPixelStreaming2AudioProducer>> FRTSPStreamer::GetAudioProducers()
	{
		TArray<TWeakPtr<IPixelStreaming2AudioProducer>> WeakArray;
		WeakArray.SetNum(CustomAudioProducers.Num());

		Algo::Transform(CustomAudioProducers, WeakArray, [](const TSharedPtr<IPixelStreaming2AudioProducer>& Shared)
		{
			return TWeakPtr<IPixelStreaming2AudioProducer>(Shared);
		});

		return WeakArray;
	}

	void FRTSPStreamer::SetConnectionURL(const FString& InConnectionURL)
	{
		ConnectionURL = InConnectionURL;
	}

	FString FRTSPStreamer::GetConnectionURL()
	{
		return ConnectionURL;
	}

	FString FRTSPStreamer::GetId()
	{
		return StreamerId;
	}

	bool FRTSPStreamer::IsConnected()
	{
		FScopeLock Lock(&StateCS);
		return Client.IsValid() && Client->IsRecording();
	}

	void FRTSPStreamer::StartStreaming()
	{
		// Ensure a clean slate if we were already streaming.
		StopStreaming();

		{
			FScopeLock Lock(&StateCS);
			DtsOffset.Reset();
			ParamCache = FParameterSets();
			ParamCache.VideoCodec = SelectedCodec;
			LastVideoSrSeconds = 0.0;
			LastAudioSrSeconds = 0.0;
			VideoPacketizer = MakeUnique<FRtpVideoPacketizer>(VIDEO_SSRC, VIDEO_PAYLOAD_TYPE);
			AudioPacketizer = MakeUnique<FRtpAudioPacketizer>(AUDIO_SSRC, AUDIO_PAYLOAD_TYPE);
		}

		// The publish endpoint is the existing PixelStreaming2.ConnectionURL, e.g.
		// rtsp://localhost:8554/mystream — the URL of an external RTSP server (MediaMTX etc.).
		FString Url = ConnectionURL;
		if (Url.IsEmpty())
		{
			Url = UPixelStreaming2PluginSettings::CVarConnectionURL.GetValueOnAnyThread();
		}
		if (Url.IsEmpty())
		{
			UE_LOGFMT(LogPixelStreamingRTSP, Error, "No ConnectionURL set; cannot publish (expected rtsp://host:port/path)");
			return;
		}

		TUniquePtr<FRTSPClient> NewClient = MakeUnique<FRTSPClient>(Url);

		TWeakPtr<FRTSPStreamer> WeakThis = AsShared();
		NewClient->OnReadyToSend = [WeakThis]()
		{
			if (TSharedPtr<FRTSPStreamer> Pinned = WeakThis.Pin())
			{
				Pinned->ForceKeyFrame();
			}
		};

		if (!NewClient->Start())
		{
			UE_LOGFMT(LogPixelStreamingRTSP, Error, "Unable to start RTSP client");
			return;
		}

		{
			FScopeLock Lock(&StateCS);
			Client = MoveTemp(NewClient);
			bIsStreaming = true;
		}

		VideoSourceGroup->Start();
	}

	void FRTSPStreamer::StopStreaming()
	{
		VideoSourceGroup->Stop();

		FScopeLock Lock(&StateCS);
		bIsStreaming = false;
		if (Client)
		{
			Client->Shutdown();
			Client.Reset();
		}
		VideoPacketizer.Reset();
		AudioPacketizer.Reset();
	}

	bool FRTSPStreamer::IsStreaming() const
	{
		return bIsStreaming;
	}

	FRTSPStreamer::FPreConnectionEvent& FRTSPStreamer::OnPreConnection()
	{
		return StreamingPreConnectionEvent;
	}

	FRTSPStreamer::FStreamingStartedEvent& FRTSPStreamer::OnStreamingStarted()
	{
		return StreamingStartedEvent;
	}

	FRTSPStreamer::FStreamingStoppedEvent& FRTSPStreamer::OnStreamingStopped()
	{
		return StreamingStoppedEvent;
	}

	void FRTSPStreamer::ForceKeyFrame()
	{
		VideoSourceGroup->ForceKeyFrame();
	}

	void FRTSPStreamer::FreezeStream(UTexture2D* Texture)
	{
	}

	void FRTSPStreamer::UnfreezeStream()
	{
	}

	void FRTSPStreamer::SendAllPlayersMessage(FString MessageType, const FString& Descriptor)
	{
	}

	void FRTSPStreamer::SendPlayerMessage(FString PlayerId, FString MessageType, const FString& Descriptor)
	{
	}

	void FRTSPStreamer::SendFileData(const TArray64<uint8>& ByteData, FString& MimeType, FString& FileExtension)
	{
	}

	void FRTSPStreamer::KickPlayer(FString PlayerId)
	{
	}

	TArray<FString> FRTSPStreamer::GetConnectedPlayers()
	{
		return {};
	}

	TWeakPtr<IPixelStreaming2InputHandler> FRTSPStreamer::GetInputHandler()
	{
		return nullptr;
	}

	void FRTSPStreamer::SetInputHandler(TSharedPtr<IPixelStreaming2InputHandler> Handler)
	{
	}

	TWeakPtr<IPixelStreaming2AudioSink> FRTSPStreamer::GetPeerAudioSink(FString PlayerId)
	{
		return nullptr;
	}

	TWeakPtr<IPixelStreaming2AudioSink> FRTSPStreamer::GetUnlistenedAudioSink()
	{
		return nullptr;
	}

	TWeakPtr<IPixelStreaming2VideoSink> FRTSPStreamer::GetPeerVideoSink(FString PlayerId)
	{
		return nullptr;
	}

	TWeakPtr<IPixelStreaming2VideoSink> FRTSPStreamer::GetUnwatchedVideoSink()
	{
		return nullptr;
	}

	void FRTSPStreamer::SetConfigOption(const FName& OptionName, const FString& Value)
	{
	}

	bool FRTSPStreamer::GetConfigOption(const FName& OptionName, FString& OutValue)
	{
		return false;
	}

	void FRTSPStreamer::PlayerRequestsBitrate(FString PlayerId, int MinBitrate, int MaxBitrate)
	{
	}

	void FRTSPStreamer::RefreshStreamBitrate()
	{
	}

	void FRTSPStreamer::OnFramePushed(TSharedPtr<FRTSPVideoBufferMultiFormat> PushedFrame)
	{
		VideoEncoder->Encode(PushedFrame);
	}

	void FRTSPStreamer::PublishParams()
	{
		// Called under StateCS. Pushes a snapshot of the cached parameter sets to the server for
		// SDP generation.
		if (!Client)
		{
			return;
		}
		FMediaPacket Packet;
		Packet.Type = EMediaPacketType::ParamsUpdate;
		Packet.Params = MakeShared<FParameterSets>(ParamCache);
		Client->EnqueueMedia(MoveTemp(Packet));
	}

	void FRTSPStreamer::OnEncodedVideo(FVideoPacket& Packet, int32 Width, int32 Height)
	{
		FScopeLock Lock(&StateCS);
		if (!bIsStreaming || !Client || !VideoPacketizer)
		{
			return;
		}

		if (!DtsOffset.IsSet())
		{
			DtsOffset = Packet.Timestamp;
		}

		const uint32 RtpTimestamp = static_cast<uint32>((Packet.Timestamp - DtsOffset.GetValue()) * static_cast<uint64>(VIDEO_CLOCK_RATE / 1000));

		switch (SelectedCodec)
		{
			case EVideoCodec::H264:
				HandleH264(Packet, Width, Height, RtpTimestamp);
				break;
			case EVideoCodec::H265:
				HandleH265(Packet, Width, Height, RtpTimestamp);
				break;
			case EVideoCodec::VP8:
			case EVideoCodec::VP9:
				HandleVPx(Packet, RtpTimestamp);
				break;
			default:
				break;
		}

		// Periodic RTCP Sender Report so receivers can lip-sync audio and video.
		const double Now = FPlatformTime::Seconds();
		if (LastVideoSrSeconds == 0.0 || (Now - LastVideoSrSeconds) >= 1.0)
		{
			LastVideoSrSeconds = Now;
			FMediaPacket Sr;
			Sr.Type = EMediaPacketType::VideoRtcp;
			Sr.Data = BuildSenderReport(VideoPacketizer->GetSsrc(), SecondsToNtp(Now), RtpTimestamp, VideoPacketizer->GetPacketCount(), VideoPacketizer->GetOctetCount());
			Client->EnqueueMedia(MoveTemp(Sr));
		}
	}

	void FRTSPStreamer::HandleH264(FVideoPacket& Packet, int32 Width, int32 Height, uint32 RtpTimestamp)
	{
		using namespace UE::AVCodecCore::H264;

		TArray<FNaluH264> Nalus;
		if (FindNALUs(Packet, Nalus).IsNotSuccess() || Nalus.Num() == 0)
		{
			return;
		}

		bool				 bParamsChanged = false;
		TArray<FMediaPacket> Out;

		for (int32 i = 0; i < Nalus.Num(); ++i)
		{
			FNaluH264&	 Nal = Nalus[i];
			const uint8* Full = Nal.Data - 1; // include the 1-byte NAL header
			const int32	 FullSize = static_cast<int32>(Nal.Size);
			if (FullSize <= 0)
			{
				continue;
			}

			if (Nal.Type == ENaluType::SequenceParameterSet)
			{
				TArray<uint8> Bytes(Full, FullSize);
				if (ParamCache.SPS != Bytes)
				{
					ParamCache.SPS = MoveTemp(Bytes);
					bParamsChanged = true;
				}
			}
			else if (Nal.Type == ENaluType::PictureParameterSet)
			{
				TArray<uint8> Bytes(Full, FullSize);
				if (ParamCache.PPS != Bytes)
				{
					ParamCache.PPS = MoveTemp(Bytes);
					bParamsChanged = true;
				}
			}

			const bool bLast = (i == Nalus.Num() - 1);
			VideoPacketizer->PacketizeNal(EVideoCodec::H264, Full, FullSize, RtpTimestamp, bLast, Out);
		}

		ParamCache.bHasVideo = (ParamCache.SPS.Num() > 0 && ParamCache.PPS.Num() > 0);
		if (bParamsChanged && ParamCache.bHasVideo)
		{
			PublishParams();
		}

		for (FMediaPacket& MediaPacket : Out)
		{
			Client->EnqueueMedia(MoveTemp(MediaPacket));
		}
	}

	void FRTSPStreamer::HandleH265(FVideoPacket& Packet, int32 Width, int32 Height, uint32 RtpTimestamp)
	{
		using namespace UE::AVCodecCore::H265;

		TArray<FNaluH265> Nalus;
		if (FindNALUs(Packet, Nalus).IsNotSuccess() || Nalus.Num() == 0)
		{
			return;
		}

		bool				 bParamsChanged = false;
		TArray<FMediaPacket> Out;

		for (int32 i = 0; i < Nalus.Num(); ++i)
		{
			FNaluH265&	 Nal = Nalus[i];
			const uint8* Full = Nal.Data - 2; // include the 2-byte NAL header
			const int32	 FullSize = static_cast<int32>(Nal.Size);
			if (FullSize <= 0)
			{
				continue;
			}

			if (Nal.Type == ENaluType::VPS_NUT)
			{
				TArray<uint8> Bytes(Full, FullSize);
				if (ParamCache.VPS != Bytes)
				{
					ParamCache.VPS = MoveTemp(Bytes);
					bParamsChanged = true;
				}
			}
			else if (Nal.Type == ENaluType::SPS_NUT)
			{
				TArray<uint8> Bytes(Full, FullSize);
				if (ParamCache.SPS != Bytes)
				{
					ParamCache.SPS = MoveTemp(Bytes);
					bParamsChanged = true;
				}
			}
			else if (Nal.Type == ENaluType::PPS_NUT)
			{
				TArray<uint8> Bytes(Full, FullSize);
				if (ParamCache.PPS != Bytes)
				{
					ParamCache.PPS = MoveTemp(Bytes);
					bParamsChanged = true;
				}
			}

			const bool bLast = (i == Nalus.Num() - 1);
			VideoPacketizer->PacketizeNal(EVideoCodec::H265, Full, FullSize, RtpTimestamp, bLast, Out);
		}

		ParamCache.bHasVideo = (ParamCache.VPS.Num() > 0 && ParamCache.SPS.Num() > 0 && ParamCache.PPS.Num() > 0);
		if (bParamsChanged && ParamCache.bHasVideo)
		{
			PublishParams();
		}

		for (FMediaPacket& MediaPacket : Out)
		{
			Client->EnqueueMedia(MoveTemp(MediaPacket));
		}
	}

	void FRTSPStreamer::HandleVPx(FVideoPacket& Packet, uint32 RtpTimestamp)
	{
		// VP8/VP9 have no NAL structure or out-of-band parameter sets: the encoded packet is the
		// whole frame bitstream, fragmented across RTP packets.
		const uint8* Data = Packet.DataPtr.Get();
		const int32	 Size = Packet.DataSize;
		if (!Data || Size <= 0)
		{
			return;
		}

		if (!ParamCache.bHasVideo)
		{
			ParamCache.bHasVideo = true;
			PublishParams();
		}

		TArray<FMediaPacket> Out;
		VideoPacketizer->PacketizeFrame(SelectedCodec, Data, Size, RtpTimestamp, Out);
		for (FMediaPacket& MediaPacket : Out)
		{
			Client->EnqueueMedia(MoveTemp(MediaPacket));
		}
	}

	void FRTSPStreamer::OnAudioBuffer(const int16_t* AudioData, int32 NumSamples, int32 NumChannels, const int32 SampleRate)
	{
		AudioEncoder->Encode(AudioData, NumSamples, NumChannels, SampleRate);
	}

	void FRTSPStreamer::OnEncodedAudio(FAudioPacket& Packet, int32 NumChannels, const int32 SampleRate)
	{
		FScopeLock Lock(&StateCS);
		if (!bIsStreaming || !Client || !AudioPacketizer)
		{
			return;
		}

		if (!DtsOffset.IsSet())
		{
			DtsOffset = Packet.Timestamp;
		}

		// Cache the audio parameters once; they drive the SDP audio media block. AAC additionally
		// needs its AudioSpecificConfig (the SDP config= field); Opus carries no out-of-band config.
		if (!ParamCache.bHasAudio)
		{
			ParamCache.bHasAudio = true;
			ParamCache.AudioCodec = AudioEncoder->GetCodec();
			ParamCache.AudioSampleRate = SampleRate;
			ParamCache.AudioChannels = NumChannels;

			if (ParamCache.AudioCodec == EAudioCodec::AAC)
			{
				const uint8 ObjectType = 2; // AAC-LC
				const uint8 RateIndex = SampleRateToMpeg4Index.FindRef(SampleRate);
				const uint8 ChannelConfig = static_cast<uint8>(NumChannels);
				ParamCache.AudioConfig[0] = (ObjectType << 3) | (RateIndex >> 1);
				ParamCache.AudioConfig[1] = ((RateIndex & 0x1) << 7) | (ChannelConfig << 3);
			}

			PublishParams();
		}

		const uint32 RtpTimestamp = static_cast<uint32>(((Packet.Timestamp - DtsOffset.GetValue()) * static_cast<uint64>(SampleRate)) / 1000ull);

		TArray<FMediaPacket> Out;
		if (AudioEncoder->GetCodec() == EAudioCodec::Opus)
		{
			AudioPacketizer->PacketizeOpus(Packet.DataPtr.Get(), Packet.DataSize, RtpTimestamp, Out);
		}
		else
		{
			AudioPacketizer->PacketizeAac(Packet.DataPtr.Get(), Packet.DataSize, RtpTimestamp, Out);
		}
		for (FMediaPacket& MediaPacket : Out)
		{
			Client->EnqueueMedia(MoveTemp(MediaPacket));
		}

		const double Now = FPlatformTime::Seconds();
		if (LastAudioSrSeconds == 0.0 || (Now - LastAudioSrSeconds) >= 1.0)
		{
			LastAudioSrSeconds = Now;
			FMediaPacket Sr;
			Sr.Type = EMediaPacketType::AudioRtcp;
			Sr.Data = BuildSenderReport(AudioPacketizer->GetSsrc(), SecondsToNtp(Now), RtpTimestamp, AudioPacketizer->GetPacketCount(), AudioPacketizer->GetOctetCount());
			Client->EnqueueMedia(MoveTemp(Sr));
		}
	}

	FRTSPStreamerFactory::FRTSPStreamerFactory()
	{
		IPixelStreaming2StreamerFactory::RegisterStreamerFactory(this);
	}

	FRTSPStreamerFactory::~FRTSPStreamerFactory()
	{
		IPixelStreaming2StreamerFactory::UnregisterStreamerFactory(this);
	}

	FString FRTSPStreamerFactory::GetStreamType()
	{
		return RTSPStreamType;
	}

	TSharedPtr<IPixelStreaming2Streamer> FRTSPStreamerFactory::CreateNewStreamer(const FString& StreamerId)
	{
		TSharedPtr<FRTSPStreamer> NewStreamer = MakeShared<FRTSPStreamer>(StreamerId);
		NewStreamer->SetVideoProducer(UE::PixelStreaming2::FVideoProducerBackBuffer::Create());
		return NewStreamer;
	}
} // namespace UE::PixelStreamingRTSP
