#pragma once

#include "CoreMinimal.h"
#include "HAL/Runnable.h"
#include "HAL/ThreadSafeBool.h"
#include "Containers/Queue.h"
#include "Templates/Function.h"
#include "UtilsRTP.h"

class FSocket;
class FRunnableThread;
class ISocketSubsystem;

namespace UE::PixelStreamingRTSP
{
	// An RTSP publishing client. Connects to an external RTSP server (e.g. MediaMTX), performs
	// the ANNOUNCE/SETUP/RECORD handshake using an SDP built from the cached codec parameter
	// sets, then streams RTP/RTCP to the server interleaved over the single RTSP TCP connection.
	//
	// Runs on its own thread. The encode threads enqueue media (RTP/RTCP packets and parameter
	// updates) via EnqueueMedia; the client thread consumes them. The only cross-thread surface
	// is the lock-free queue and the start/stop lifecycle.
	class FRTSPClient : public FRunnable
	{
	public:
		// InUrl is the full publish endpoint, e.g. rtsp://localhost:8554/mystream.
		explicit FRTSPClient(const FString& InUrl);
		virtual ~FRTSPClient() override;

		// Launches the client thread (which connects, waits for parameter sets, handshakes, then
		// streams). Returns false only if the thread could not be created.
		bool Start();
		// Stops streaming, sends TEARDOWN, and tears down the socket/thread.
		void Shutdown();

		// Thread-safe: enqueue a media packet (RTP/RTCP) or a ParamsUpdate.
		void EnqueueMedia(FMediaPacket&& Packet);

		// True once RECORD has succeeded and media is flowing to the server.
		bool IsRecording() const { return bRecording; }

		// Bound by the streamer; invoked (on the client thread) just before streaming starts so a
		// keyframe can be forced, ensuring the publish begins with a decodable frame.
		TFunction<void()> OnReadyToSend;

		// Begin FRunnable Interface
		virtual uint32 Run() override;
		virtual void   Stop() override { bStopRequested = true; }
		// End FRunnable Interface

	private:
		struct FResponse
		{
			int32				   Code = 0;
			TMap<FString, FString> Headers; // keys lowercased
			FString				   Body;
		};

		bool Connect();
		bool WaitForParams();
		bool ParamsReady() const;
		bool Handshake();

		bool SendRequest(const FString& Method, const FString& RequestUrl, const FString& ExtraHeaders, const FString& Body, FResponse& OutResponse);
		bool ReadResponse(FResponse& OutResponse, double TimeoutSeconds);
		bool TryParseResponse(FResponse& OutResponse);

		void ProcessQueueDuringWait();
		void FlushQueue();
		void DrainAndSend();
		void ReadAndDiscard();

		bool SendAll(const uint8* Data, int32 Size);
		bool SendInterleaved(uint8 Channel, const TArray<uint8>& Payload);

		static FString TrackUrl(const FString& BaseUrl, int32 TrackId);

		FString			  Url;
		FString			  Host;
		int32			  Port = 8554;

		ISocketSubsystem* SocketSubsystem = nullptr;
		FSocket*		  Socket = nullptr;
		FRunnableThread*  Thread = nullptr;
		FThreadSafeBool	  bStopRequested{ false };
		FThreadSafeBool	  bRecording{ false };

		TQueue<FMediaPacket, EQueueMode::Mpsc> MediaQueue;

		// Latest parameter sets, updated as ParamsUpdate packets are drained. Client-thread only.
		FParameterSets	  Params;

		int32			  CSeq = 1;
		FString			  SessionId;
		bool			  bAudioAnnounced = false;
		double			  StreamStartSeconds = 0.0;

		// Accumulates bytes read from the socket while parsing RTSP responses.
		TArray<uint8>	  RecvBuffer;

		// Interleaved channel assignment proposed in SETUP (RTP/RTCP per track).
		static constexpr uint8 ChVideoRtp = 0;
		static constexpr uint8 ChVideoRtcp = 1;
		static constexpr uint8 ChAudioRtp = 2;
		static constexpr uint8 ChAudioRtcp = 3;

		// How long to wait for the first audio frame before announcing video-only.
		static constexpr double AudioGraceSeconds = 0.75;
	};
} // namespace UE::PixelStreamingRTSP
