#include "RTSPClient.h"

#include "Logging.h"
#include "SDP.h"

#include "Sockets.h"
#include "SocketSubsystem.h"
#include "IPAddress.h"
#include "HAL/RunnableThread.h"

namespace UE::PixelStreamingRTSP
{
	namespace
	{
		// Returns the "Session" header value stripped of any ";timeout=..." suffix.
		FString ParseSessionId(const FString& HeaderValue)
		{
			FString Id = HeaderValue;
			int32	SemiIdx = INDEX_NONE;
			if (Id.FindChar(TEXT(';'), SemiIdx))
			{
				Id = Id.Left(SemiIdx);
			}
			return Id.TrimStartAndEnd();
		}

		int32 FindHeaderTerminator(const TArray<uint8>& Buffer)
		{
			for (int32 i = 0; i + 3 < Buffer.Num(); ++i)
			{
				if (Buffer[i] == '\r' && Buffer[i + 1] == '\n' && Buffer[i + 2] == '\r' && Buffer[i + 3] == '\n')
				{
					return i;
				}
			}
			return INDEX_NONE;
		}
	} // namespace

	FRTSPClient::FRTSPClient(const FString& InUrl)
	{
		// Parse host/port from the URL; keep the full URL (with scheme) for request lines.
		int32	SchemeIdx = InUrl.Find(TEXT("://"));
		FString Rest = (SchemeIdx != INDEX_NONE) ? InUrl.RightChop(SchemeIdx + 3) : InUrl;

		FString Authority = Rest;
		int32	SlashIdx = INDEX_NONE;
		if (Rest.FindChar(TEXT('/'), SlashIdx))
		{
			Authority = Rest.Left(SlashIdx);
		}

		Host = Authority;
		int32 ColonIdx = INDEX_NONE;
		if (Authority.FindChar(TEXT(':'), ColonIdx))
		{
			Host = Authority.Left(ColonIdx);
			const int32 ParsedPort = FCString::Atoi(*Authority.RightChop(ColonIdx + 1));
			Port = (ParsedPort > 0) ? ParsedPort : 8554;
		}

		Url = (SchemeIdx != INDEX_NONE) ? InUrl : (TEXT("rtsp://") + InUrl);
	}

	FRTSPClient::~FRTSPClient()
	{
		Shutdown();
	}

	bool FRTSPClient::Start()
	{
		bStopRequested = false;
		Thread = FRunnableThread::Create(this, TEXT("PixelStreamingRTSPClient"), 0, TPri_AboveNormal);
		if (!Thread)
		{
			UE_LOGFMT(LogPixelStreamingRTSP, Error, "RTSP client: failed to create client thread");
			return false;
		}
		return true;
	}

	void FRTSPClient::Shutdown()
	{
		bStopRequested = true;

		if (Thread)
		{
			Thread->Kill(true /* bShouldWait */);
			delete Thread;
			Thread = nullptr;
		}

		if (Socket)
		{
			Socket->Close();
			if (SocketSubsystem)
			{
				SocketSubsystem->DestroySocket(Socket);
			}
			Socket = nullptr;
		}

		FMediaPacket Discard;
		while (MediaQueue.Dequeue(Discard))
		{
		}
	}

	void FRTSPClient::EnqueueMedia(FMediaPacket&& Packet)
	{
		MediaQueue.Enqueue(MoveTemp(Packet));
	}

	uint32 FRTSPClient::Run()
	{
		StreamStartSeconds = FPlatformTime::Seconds();

		if (!Connect())
		{
			return 0;
		}

		if (!WaitForParams())
		{
			return 0; // stopped before parameter sets were available
		}

		if (!Handshake())
		{
			UE_LOGFMT(LogPixelStreamingRTSP, Error, "RTSP client: handshake with {0} failed", Url);
			return 0;
		}

		// Discard any backlog accumulated during the handshake, then ask for a keyframe so the
		// publish begins with a decodable frame.
		FlushQueue();
		if (OnReadyToSend)
		{
			OnReadyToSend();
		}
		bRecording = true;
		UE_LOGFMT(LogPixelStreamingRTSP, Log, "RTSP client publishing to {0}", Url);

		while (!bStopRequested)
		{
			DrainAndSend();
			ReadAndDiscard();
			FPlatformProcess::SleepNoStats(0.002f);
		}

		bRecording = false;

		// Best-effort TEARDOWN so the server releases the path promptly.
		if (Socket && !SessionId.IsEmpty())
		{
			FResponse Response;
			SendRequest(TEXT("TEARDOWN"), Url, FString::Printf(TEXT("Session: %s\r\n"), *SessionId), FString(), Response);
		}

		return 0;
	}

	bool FRTSPClient::Connect()
	{
		SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		if (!SocketSubsystem)
		{
			UE_LOGFMT(LogPixelStreamingRTSP, Error, "RTSP client: no socket subsystem available");
			return false;
		}

		TSharedRef<FInternetAddr> Addr = SocketSubsystem->CreateInternetAddr();
		bool					  bValidIp = false;
		Addr->SetIp(*Host, bValidIp);
		if (!bValidIp)
		{
			// Resolve a hostname (e.g. "localhost").
			FAddressInfoResult Result = SocketSubsystem->GetAddressInfo(*Host, nullptr, EAddressInfoFlags::Default, NAME_None);
			if (Result.Results.Num() == 0)
			{
				UE_LOGFMT(LogPixelStreamingRTSP, Error, "RTSP client: could not resolve host '{0}'", Host);
				return false;
			}
			Addr = Result.Results[0].Address->Clone();
		}
		Addr->SetPort(Port);

		Socket = SocketSubsystem->CreateSocket(NAME_Stream, TEXT("PixelStreamingRTSPClient"), Addr->GetProtocolType());
		if (!Socket)
		{
			UE_LOGFMT(LogPixelStreamingRTSP, Error, "RTSP client: failed to create socket");
			return false;
		}

		if (!Socket->Connect(*Addr))
		{
			UE_LOGFMT(LogPixelStreamingRTSP, Error, "RTSP client: failed to connect to {0}:{1}", Host, Port);
			SocketSubsystem->DestroySocket(Socket);
			Socket = nullptr;
			return false;
		}

		Socket->SetNonBlocking(true);
		return true;
	}

	bool FRTSPClient::ParamsReady() const
	{
		if (!Params.bHasVideo)
		{
			return false;
		}

		bool bVideoReady = false;
		switch (Params.VideoCodec)
		{
			case EVideoCodec::H264:
				bVideoReady = Params.SPS.Num() > 0 && Params.PPS.Num() > 0;
				break;
			case EVideoCodec::H265:
				bVideoReady = Params.VPS.Num() > 0 && Params.SPS.Num() > 0 && Params.PPS.Num() > 0;
				break;
			case EVideoCodec::VP8:
			case EVideoCodec::VP9:
				bVideoReady = true;
				break;
			default:
				break;
		}
		if (!bVideoReady)
		{
			return false;
		}

		if (Params.bHasAudio)
		{
			return true;
		}

		// Video is ready but no audio yet — allow a short grace period for the first audio frame
		// before publishing video-only.
		return (FPlatformTime::Seconds() - StreamStartSeconds) > AudioGraceSeconds;
	}

	void FRTSPClient::ProcessQueueDuringWait()
	{
		FMediaPacket Packet;
		while (MediaQueue.Dequeue(Packet))
		{
			if (Packet.Type == EMediaPacketType::ParamsUpdate && Packet.Params.IsValid())
			{
				Params = *Packet.Params;
			}
			// Media produced before RECORD is dropped.
		}
	}

	bool FRTSPClient::WaitForParams()
	{
		while (!bStopRequested)
		{
			ProcessQueueDuringWait();
			if (ParamsReady())
			{
				return true;
			}
			FPlatformProcess::SleepNoStats(0.01f);
		}
		return false;
	}

	FString FRTSPClient::TrackUrl(const FString& BaseUrl, int32 TrackId)
	{
		FString Base = BaseUrl;
		Base.RemoveFromEnd(TEXT("/"));
		return FString::Printf(TEXT("%s/trackID=%d"), *Base, TrackId);
	}

	bool FRTSPClient::Handshake()
	{
		FResponse Response;

		if (!SendRequest(TEXT("OPTIONS"), Url, FString(), FString(), Response) || Response.Code != 200)
		{
			return false;
		}

		FString Sdp;
		if (!BuildSdp(Params, TEXT("PixelStreamingRTSP"), Sdp))
		{
			return false;
		}
		if (!SendRequest(TEXT("ANNOUNCE"), Url, TEXT("Content-Type: application/sdp\r\n"), Sdp, Response) || Response.Code != 200)
		{
			return false;
		}

		// SETUP video (track 0) — we propose interleaved channels and record mode.
		{
			const FString Transport = FString::Printf(TEXT("Transport: RTP/AVP/TCP;unicast;interleaved=%d-%d;mode=record\r\n"), ChVideoRtp, ChVideoRtcp);
			if (!SendRequest(TEXT("SETUP"), TrackUrl(Url, VIDEO_TRACK_ID), Transport, FString(), Response) || Response.Code != 200)
			{
				return false;
			}
			if (const FString* SessionHeader = Response.Headers.Find(TEXT("session")))
			{
				SessionId = ParseSessionId(*SessionHeader);
			}
		}

		// SETUP audio (track 1) if announced. Audio failing is non-fatal; we continue video-only.
		if (Params.bHasAudio)
		{
			FString Headers;
			if (!SessionId.IsEmpty())
			{
				Headers += FString::Printf(TEXT("Session: %s\r\n"), *SessionId);
			}
			Headers += FString::Printf(TEXT("Transport: RTP/AVP/TCP;unicast;interleaved=%d-%d;mode=record\r\n"), ChAudioRtp, ChAudioRtcp);

			if (SendRequest(TEXT("SETUP"), TrackUrl(Url, AUDIO_TRACK_ID), Headers, FString(), Response) && Response.Code == 200)
			{
				bAudioAnnounced = true;
				if (const FString* SessionHeader = Response.Headers.Find(TEXT("session")))
				{
					SessionId = ParseSessionId(*SessionHeader);
				}
			}
			else
			{
				UE_LOGFMT(LogPixelStreamingRTSP, Warning, "RTSP client: audio SETUP failed; publishing video-only");
			}
		}

		// RECORD.
		const FString RecordHeaders = FString::Printf(TEXT("Session: %s\r\nRange: npt=0.000-\r\n"), *SessionId);
		if (!SendRequest(TEXT("RECORD"), Url, RecordHeaders, FString(), Response) || Response.Code != 200)
		{
			return false;
		}

		return true;
	}

	bool FRTSPClient::SendRequest(const FString& Method, const FString& RequestUrl, const FString& ExtraHeaders, const FString& Body, FResponse& OutResponse)
	{
		FTCHARToUTF8 BodyUtf8(*Body);

		FString Request = FString::Printf(TEXT("%s %s RTSP/1.0\r\n"), *Method, *RequestUrl);
		Request += FString::Printf(TEXT("CSeq: %d\r\n"), CSeq++);
		Request += TEXT("User-Agent: PixelStreamingRTSP\r\n");
		Request += ExtraHeaders;
		if (BodyUtf8.Length() > 0)
		{
			Request += FString::Printf(TEXT("Content-Length: %d\r\n"), BodyUtf8.Length());
		}
		Request += TEXT("\r\n");

		FTCHARToUTF8 HeadUtf8(*Request);

		TArray<uint8> Out;
		Out.Append(reinterpret_cast<const uint8*>(HeadUtf8.Get()), HeadUtf8.Length());
		if (BodyUtf8.Length() > 0)
		{
			Out.Append(reinterpret_cast<const uint8*>(BodyUtf8.Get()), BodyUtf8.Length());
		}

		if (!SendAll(Out.GetData(), Out.Num()))
		{
			return false;
		}

		return ReadResponse(OutResponse, 5.0);
	}

	bool FRTSPClient::TryParseResponse(FResponse& OutResponse)
	{
		const int32 TerminatorIdx = FindHeaderTerminator(RecvBuffer);
		if (TerminatorIdx == INDEX_NONE)
		{
			return false;
		}
		const int32 HeaderLen = TerminatorIdx + 4;

		// Convert the header block (ASCII) to a string and parse it.
		TArray<ANSICHAR> HeaderBytes;
		HeaderBytes.Append(reinterpret_cast<const ANSICHAR*>(RecvBuffer.GetData()), HeaderLen);
		HeaderBytes.Add('\0');
		const FString HeaderText = UTF8_TO_TCHAR(HeaderBytes.GetData());

		TArray<FString> Lines;
		HeaderText.ParseIntoArray(Lines, TEXT("\r\n"), true);

		OutResponse.Code = 0;
		OutResponse.Headers.Reset();
		OutResponse.Body.Reset();

		if (Lines.Num() > 0)
		{
			// Status line: "RTSP/1.0 200 OK".
			TArray<FString> StatusTokens;
			Lines[0].ParseIntoArray(StatusTokens, TEXT(" "), true);
			if (StatusTokens.Num() >= 2)
			{
				OutResponse.Code = FCString::Atoi(*StatusTokens[1]);
			}
		}
		for (int32 i = 1; i < Lines.Num(); ++i)
		{
			FString Key, Value;
			if (Lines[i].Split(TEXT(":"), &Key, &Value))
			{
				OutResponse.Headers.Add(Key.TrimStartAndEnd().ToLower(), Value.TrimStartAndEnd());
			}
		}

		int32 ContentLength = 0;
		if (const FString* ContentLengthHeader = OutResponse.Headers.Find(TEXT("content-length")))
		{
			ContentLength = FCString::Atoi(**ContentLengthHeader);
		}

		if (RecvBuffer.Num() < HeaderLen + ContentLength)
		{
			return false; // wait for the rest of the body
		}

		if (ContentLength > 0)
		{
			TArray<ANSICHAR> BodyBytes;
			BodyBytes.Append(reinterpret_cast<const ANSICHAR*>(RecvBuffer.GetData()) + HeaderLen, ContentLength);
			BodyBytes.Add('\0');
			OutResponse.Body = UTF8_TO_TCHAR(BodyBytes.GetData());
		}

		RecvBuffer.RemoveAt(0, HeaderLen + ContentLength, EAllowShrinking::No);
		return true;
	}

	bool FRTSPClient::ReadResponse(FResponse& OutResponse, double TimeoutSeconds)
	{
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;

		while (FPlatformTime::Seconds() < Deadline && !bStopRequested)
		{
			if (TryParseResponse(OutResponse))
			{
				return true;
			}

			uint32 Pending = 0;
			if (Socket->HasPendingData(Pending) && Pending > 0)
			{
				const int32 ToRead = FMath::Min(static_cast<int32>(Pending), 8192);
				const int32 Start = RecvBuffer.Num();
				RecvBuffer.AddUninitialized(ToRead);
				int32 BytesRead = 0;
				if (!Socket->Recv(RecvBuffer.GetData() + Start, ToRead, BytesRead, ESocketReceiveFlags::None) || BytesRead <= 0)
				{
					RecvBuffer.SetNum(Start, EAllowShrinking::No);
					return false;
				}
				if (BytesRead < ToRead)
				{
					RecvBuffer.SetNum(Start + BytesRead, EAllowShrinking::No);
				}
			}
			else
			{
				Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(50));
			}
		}
		return false;
	}

	void FRTSPClient::FlushQueue()
	{
		FMediaPacket Discard;
		while (MediaQueue.Dequeue(Discard))
		{
		}
	}

	void FRTSPClient::DrainAndSend()
	{
		FMediaPacket Packet;
		while (!bStopRequested && MediaQueue.Dequeue(Packet))
		{
			switch (Packet.Type)
			{
				case EMediaPacketType::ParamsUpdate:
					if (Packet.Params.IsValid())
					{
						Params = *Packet.Params;
					}
					break;
				case EMediaPacketType::VideoRtp:
					SendInterleaved(ChVideoRtp, Packet.Data);
					break;
				case EMediaPacketType::VideoRtcp:
					SendInterleaved(ChVideoRtcp, Packet.Data);
					break;
				case EMediaPacketType::AudioRtp:
					if (bAudioAnnounced)
					{
						SendInterleaved(ChAudioRtp, Packet.Data);
					}
					break;
				case EMediaPacketType::AudioRtcp:
					if (bAudioAnnounced)
					{
						SendInterleaved(ChAudioRtcp, Packet.Data);
					}
					break;
			}
		}
	}

	void FRTSPClient::ReadAndDiscard()
	{
		// The server may send RTCP receiver reports or keepalive responses interleaved on the
		// connection. We don't act on them, but we must drain them so the socket buffer doesn't
		// fill. A read failure or graceful close stops the client.
		uint32 Pending = 0;
		while (Socket->HasPendingData(Pending))
		{
			if (Pending == 0)
			{
				bStopRequested = true;
				return;
			}
			uint8		Scratch[2048];
			const int32 ToRead = FMath::Min(static_cast<int32>(Pending), 2048);
			int32		BytesRead = 0;
			if (!Socket->Recv(Scratch, ToRead, BytesRead, ESocketReceiveFlags::None) || BytesRead <= 0)
			{
				bStopRequested = true;
				return;
			}
		}
	}

	bool FRTSPClient::SendAll(const uint8* Data, int32 Size)
	{
		int32		 TotalSent = 0;
		const double Deadline = FPlatformTime::Seconds() + 5.0;

		while (TotalSent < Size && !bStopRequested)
		{
			int32 BytesSent = 0;
			if (Socket->Send(Data + TotalSent, Size - TotalSent, BytesSent) && BytesSent > 0)
			{
				TotalSent += BytesSent;
				continue;
			}

			// Non-blocking socket buffer full (or transient): wait for writability and retry.
			if (FPlatformTime::Seconds() >= Deadline)
			{
				return false;
			}
			Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromMilliseconds(50));
		}
		return TotalSent >= Size;
	}

	bool FRTSPClient::SendInterleaved(uint8 Channel, const TArray<uint8>& Payload)
	{
		TArray<uint8> Frame;
		Frame.Reserve(4 + Payload.Num());
		Frame.Add('$');
		Frame.Add(Channel);
		AppendU16(Frame, static_cast<uint16>(Payload.Num()));
		Frame.Append(Payload);
		return SendAll(Frame.GetData(), Frame.Num());
	}
} // namespace UE::PixelStreamingRTSP
