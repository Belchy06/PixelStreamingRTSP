#pragma once

#include "CoreMinimal.h"
#include "HAL/Runnable.h"
#include "HAL/ThreadSafeBool.h"
#include "HAL/ThreadSafeCounter.h"
#include "Containers/Queue.h"
#include "Templates/Function.h"
#include "UtilsRTP.h"

class FSocket;
class FRunnableThread;
class ISocketSubsystem;

namespace UE::PixelStreamingRTSP
{
	class FRTSPConnection;

	// A minimal multi-client RTSP server. Runs its own thread that accepts TCP control
	// connections, drives each client's RTSP state machine, and fans out media packets enqueued
	// by the streamer's encode threads to every PLAYing client. All connection and parameter
	// state is touched only on the server thread, so the only cross-thread surface is the
	// lock-free media queue (EnqueueMedia) and the start/stop lifecycle.
	class FRTSPServer : public FRunnable
	{
	public:
		FRTSPServer(const FString& InBindAddress, int32 InPort, const FString& InMount, const FString& InSessionName);
		virtual ~FRTSPServer() override;

		// Binds the listen socket and starts the server thread. Returns false if the socket could
		// not be created/bound (e.g. port in use).
		bool Start();
		// Stops the server thread and tears down all sockets/connections.
		void Shutdown();

		// Thread-safe: enqueue a media packet (RTP/RTCP) or a ParamsUpdate for fan-out.
		void EnqueueMedia(FMediaPacket&& Packet);

		// Server-thread-only accessors used by FRTSPConnection while handling requests.
		const FParameterSets& GetParams() const { return CurrentParams; }
		const FString&		  GetMount() const { return Mount; }
		const FString&		  GetSessionName() const { return SessionName; }
		ISocketSubsystem*	  GetSocketSubsystem() const { return SocketSubsystem; }

		// Number of clients currently PLAYing (read on the streamer thread for IsConnected()).
		int32 GetPlayingClientCount() const { return PlayingClientCount.GetValue(); }

		// Adjusts the playing-client count. Called by FRTSPConnection on PLAY/TEARDOWN/close.
		void OnClientPlayingChanged(int32 Delta) { PlayingClientCount.Add(Delta); }

		// Bound by the streamer; invoked (on the server thread) when a client issues PLAY so a
		// fresh keyframe can be forced for the new viewer.
		TFunction<void()> OnClientPlay;
		void			  NotifyClientPlay()
		{
			if (OnClientPlay)
			{
				OnClientPlay();
			}
		}

		// Begin FRunnable Interface
		virtual uint32 Run() override;
		virtual void   Stop() override { bStopRequested = true; }
		// End FRunnable Interface

	private:
		void AcceptNewConnections();
		void DrainMediaQueue();
		void TickConnections();

		FString BindAddress;
		int32	Port;
		FString Mount;
		FString SessionName;

		ISocketSubsystem* SocketSubsystem = nullptr;
		FSocket*		  ListenSocket = nullptr;
		FRunnableThread*  Thread = nullptr;
		std::atomic<bool> bStopRequested{ false };

		TArray<TUniquePtr<FRTSPConnection>> Connections;

		TQueue<FMediaPacket, EQueueMode::Mpsc> MediaQueue;

		// Updated as ParamsUpdate packets are drained; read by DESCRIBE. Server-thread only.
		FParameterSets CurrentParams;

		uint32			   SessionIdCounter = 0;
		FThreadSafeCounter PlayingClientCount;
	};
} // namespace UE::PixelStreamingRTSP
