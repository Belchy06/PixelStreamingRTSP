#pragma once

#include "IPixelStreaming2Streamer.h"
#include "RTSPAudioCapturer.h"
#include "RTSPAudioEncoder.h"
#include "RTSPVideoBufferMultiFormat.h"
#include "RTSPVideoCapturer.h"
#include "RTSPVideoEncoder.h"
#include "RTSPVideoSource.h"
#include "RTPPacketizer.h"
#include "RTSPClient.h"
#include "UtilsRTP.h"
#include "VideoSource.h"
#include "VideoSourceGroup.h"

namespace UE::PixelStreamingRTSP
{
	using namespace UE::PixelStreaming2;

	class FRTSPStreamer : public IPixelStreaming2Streamer, public TSharedFromThis<FRTSPStreamer>
	{
	public:
		FRTSPStreamer(const FString& StreamerId);
		virtual ~FRTSPStreamer() override;

		virtual void											Initialize() override;
		virtual void											SetStreamFPS(int32 InFramesPerSecond) override;
		virtual int32											GetStreamFPS() override;
		virtual void											SetCoupleFramerate(bool bCouple) override;
		virtual void											SetVideoProducer(TSharedPtr<IPixelStreaming2VideoProducer> Producer) override;
		virtual TWeakPtr<IPixelStreaming2VideoProducer>			GetVideoProducer() override;
		virtual void											AddAudioProducer(TSharedPtr<IPixelStreaming2AudioProducer> AudioProducer) override;
		virtual void											RemoveAudioProducer(TSharedPtr<IPixelStreaming2AudioProducer> AudioProducer) override;
		virtual TArray<TWeakPtr<IPixelStreaming2AudioProducer>> GetAudioProducers() override;
		virtual void											SetConnectionURL(const FString& InConnectionURL) override;
		virtual FString											GetConnectionURL() override;
		virtual FString											GetId() override;
		virtual bool											IsConnected() override;
		virtual void											StartStreaming() override;
		virtual void											StopStreaming() override;
		virtual bool											IsStreaming() const;
		virtual FPreConnectionEvent&							OnPreConnection() override;
		virtual FStreamingStartedEvent&							OnStreamingStarted() override;
		virtual FStreamingStoppedEvent&							OnStreamingStopped() override;
		virtual void											ForceKeyFrame() override;
		virtual void											FreezeStream(UTexture2D* Texture) override;
		virtual void											UnfreezeStream() override;
		virtual void											SendAllPlayersMessage(FString MessageType, const FString& Descriptor) override;
		virtual void											SendPlayerMessage(FString PlayerId, FString MessageType, const FString& Descriptor) override;
		virtual void											SendFileData(const TArray64<uint8>& ByteData, FString& MimeType, FString& FileExtension) override;
		virtual void											KickPlayer(FString PlayerId) override;
		virtual TArray<FString>									GetConnectedPlayers() override;
		virtual TWeakPtr<IPixelStreaming2InputHandler>			GetInputHandler() override;
		virtual void											SetInputHandler(TSharedPtr<IPixelStreaming2InputHandler> Handler) override;
		virtual TWeakPtr<IPixelStreaming2AudioSink>				GetPeerAudioSink(FString PlayerId) override;
		virtual TWeakPtr<IPixelStreaming2AudioSink>				GetUnlistenedAudioSink() override;
		virtual TWeakPtr<IPixelStreaming2VideoSink>				GetPeerVideoSink(FString PlayerId) override;
		virtual TWeakPtr<IPixelStreaming2VideoSink>				GetUnwatchedVideoSink() override;
		virtual void											SetConfigOption(const FName& OptionName, const FString& Value) override;
		virtual bool											GetConfigOption(const FName& OptionName, FString& OutValue) override;
		virtual void											PlayerRequestsBitrate(FString PlayerId, int MinBitrate, int MaxBitrate) override;
		virtual void											RefreshStreamBitrate() override;

	private:
		void OnFramePushed(TSharedPtr<FRTSPVideoBufferMultiFormat> PushedFrame);
		void OnEncodedVideo(FVideoPacket& Packet, int32 Width, int32 Height);
		void OnAudioBuffer(const int16_t* AudioData, int32 NumSamples, int32 NumChannels, const int32 SampleRate);
		void OnEncodedAudio(FAudioPacket& Packet, int32 NumChannels, const int32 SampleRate);

		void HandleH264(FVideoPacket& Packet, int32 Width, int32 Height, uint32 RtpTimestamp);
		void HandleH265(FVideoPacket& Packet, int32 Width, int32 Height, uint32 RtpTimestamp);
		void HandleVPx(FVideoPacket& Packet, uint32 RtpTimestamp);

		// Pushes a fresh copy of the cached parameter sets to the server so DESCRIBE can build SDP.
		void PublishParams();

	private:
		FPreConnectionEvent	   StreamingPreConnectionEvent;
		FStreamingStartedEvent StreamingStartedEvent;
		FStreamingStoppedEvent StreamingStoppedEvent;

		FString			  StreamerId;
		FString			  ConnectionURL;
		bool			  bIsStreaming;

		EVideoCodec		  SelectedCodec = EVideoCodec::H264;

		// Shared time base for audio + video, so their RTP timelines (and RTCP SRs) line up.
		FCriticalSection  StateCS;
		TOptional<uint64> DtsOffset;
		FParameterSets	  ParamCache;

		double			  LastVideoSrSeconds = 0.0;
		double			  LastAudioSrSeconds = 0.0;

		TUniquePtr<FRTSPClient>			 Client;
		TUniquePtr<FRtpVideoPacketizer>	 VideoPacketizer;
		TUniquePtr<FRtpAudioPacketizer>	 AudioPacketizer;

		TSharedPtr<FRTSPVideoCapturer> VideoCapturer;
		TSharedPtr<FVideoSourceGroup>  VideoSourceGroup;
		TSharedPtr<FRTSPVideoSource>   VideoSource;
		TSharedPtr<IRTSPVideoEncoder>  VideoEncoder;

		TSharedPtr<FRTSPAudioCapturer> AudioCapturer;
		TSharedPtr<IRTSPAudioEncoder>  AudioEncoder;

		FCriticalSection								  CustomAudioProducersCS;
		TArray<TSharedPtr<IPixelStreaming2AudioProducer>> CustomAudioProducers;
	};

	class FRTSPStreamerFactory : public IPixelStreaming2StreamerFactory
	{
	public:
		FRTSPStreamerFactory();
		virtual ~FRTSPStreamerFactory() override;

		virtual FString								 GetStreamType() override;
		virtual TSharedPtr<IPixelStreaming2Streamer> CreateNewStreamer(const FString& StreamerId) override;
	};
} // namespace UE::PixelStreamingRTSP
