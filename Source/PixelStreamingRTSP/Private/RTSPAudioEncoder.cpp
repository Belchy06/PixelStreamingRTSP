#include "RTSPAudioEncoder.h"

#include "Audio/Encoders/Configs/AudioEncoderConfigOpus.h"
#include "Logging.h"
#include "PixelStreaming2PluginSettings.h" // UE::PixelStreaming2::GetEnumFromCVar
#include "PixelStreamingRTSPPluginSettings.h"
#include "SampleBuffer.h"
#include "Serialization.h"
#include "Serialization/BufferArchive.h"
#include "Templates/SharedPointer.h"
#include "UtilsCore.h"
#include "UtilsVideo.h"

namespace UE::PixelStreamingRTSP
{
	TSharedPtr<class IRTSPAudioEncoder> CreateAudioEncoder()
	{
		// RTSP/RTP can carry either AAC (RFC 3640) or Opus (RFC 7587). Honor the configured codec,
		// clamped to those two; Undefined/MAX (or any other value) falls back to AAC.
		EAudioCodec		  Codec = EAudioCodec::AAC;
		const EAudioCodec Requested = UE::PixelStreaming2::GetEnumFromCVar<EAudioCodec>(UPixelStreamingRTSPPluginSettings::CVarAudioCodec);
		switch (Requested)
		{
			case EAudioCodec::AAC:
			case EAudioCodec::Opus:
				Codec = Requested;
				break;
			default:
				Codec = EAudioCodec::AAC;
				UE_LOGFMT(LogPixelStreamingRTSP, Warning, "RTSP supports AAC/Opus audio; requested codec is unsupported, falling back to AAC");
				break;
		}

		IRTSPAudioEncoder* Encoder = new TRTSPAudioEncoder<FAudioResourceCPU>(Codec);
		if (!Encoder)
		{
			UE_LOGFMT(LogPixelStreamingRTSP, Error, "Failed to create encoder!");
			return nullptr;
		}

		return TSharedPtr<IRTSPAudioEncoder>(Encoder);
	}

	template <std::derived_from<FAudioResource> TAudioResource>
	TRTSPAudioEncoder<TAudioResource>::TRTSPAudioEncoder(EAudioCodec InCodec)
		: Codec(InCodec)
	{
		if (Codec == EAudioCodec::Opus)
		{
			FAudioEncoderConfigOpus AudioConfig;
			Encoder = FAudioEncoder::CreateChecked<TAudioResource>(FAVDevice::GetHardwareDevice(), AudioConfig);
			// Opus frames hold a fixed number of samples per channel for the configured frame size/rate.
			SamplesPerFrame = static_cast<uint64>(GetOpusFrameSizeSamples(AudioConfig.FrameSize, AudioConfig.Samplerate));
		}
		else
		{
			FAudioEncoderConfigAAC AudioConfig;
			Encoder = FAudioEncoder::CreateChecked<TAudioResource>(FAVDevice::GetHardwareDevice(), AudioConfig);
			// AAC-LC emits exactly 1024 samples per channel per frame.
			SamplesPerFrame = 1024;
		}
	}

	UE_DISABLE_OPTIMIZATION
	template <std::derived_from<FAudioResource> TAudioResource>
	void TRTSPAudioEncoder<TAudioResource>::Encode(const int16_t* AudioData, int32 NumSamples, int32 NumChannels, const int32 SampleRate)
	{
		if (!Encoder)
		{
			return;
		}

		UpdateConfig(NumChannels, SampleRate);

		FAVLayout const		   ResourceLayout = FAVLayout(NumSamples, 0, NumSamples);
		float				   Duration = ((float)NumSamples / (float)SampleRate) / (float)NumChannels;
		FAudioDescriptor const ResourceDescriptor = FAudioDescriptor(NumSamples, Duration);

		Audio::TSampleBuffer<float> Buffer(AudioData, NumSamples, NumChannels, SampleRate);

		TSharedPtr<FAudioResourceCPU> AudioResource = MakeShared<FAudioResourceCPU>(
			Encoder->GetDevice().ToSharedRef(),
			MakeShareable(new float[ResourceLayout.Size]),
			ResourceLayout,
			ResourceDescriptor);

		// The resource holds float samples, so copy the full byte size of the buffer.
		// (ResourceLayout.Size is a sample count, not a byte count — using it here would copy
		// only a quarter of the data and leave the rest uninitialized, producing distortion.)
		FMemory::Memcpy(AudioResource->GetRaw().Get(), Buffer.GetArrayView().GetData(), NumSamples * sizeof(float));

		uint64_t Timestamp = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64());

		// Anchor audio to the wall clock once, so its timeline shares a base with video.
		if (!AudioStartMs.IsSet())
		{
			AudioStartMs = Timestamp;
		}

		FAVResult Result = Encoder->SendFrame(AudioResource, Timestamp);
		if (Result.IsNotSuccess())
		{
			UE_LOGFMT(LogPixelStreamingRTSP, Warning, "TRTSPAudioEncoder. SendFrame failed: {0}", Result.Message);
		}

		// Broadcast each encoded frame on its own. Each frame is a complete raw access unit (AAC
		// or Opus) and must map to exactly one RTP audio payload — concatenating frames into a
		// single packet produces an undecodable stream.
		FAudioPacket Packet;
		while (Encoder->ReceivePacket(Packet))
		{
			// Frames hold a fixed number of samples (SamplesPerFrame), so derive a uniform PTS from
			// the frame count instead of the (jittery) wall-clock drain time. Input arrives in 10ms
			// chunks but frames are longer (AAC ~21.3ms, Opus 20ms), so drains are irregular; tagging
			// frames with capture time would make the timestamps non-uniform and stutter on playback.
			Packet.Timestamp = AudioStartMs.GetValue() + (FrameCount * SamplesPerFrame * 1000ull) / SampleRate;
			++FrameCount;

			OnEncodedAudio.Broadcast(Packet, NumChannels, SampleRate);
		}
	}

	template <std::derived_from<FAudioResource> TAudioResource>
	void TRTSPAudioEncoder<TAudioResource>::UpdateConfig(int32 NumChannels, const int32 SampleRate)
	{
		if (!Encoder)
		{
			return;
		}

		FAudioEncoderConfig	 AudioConfigMinimal = Encoder->GetMinimalConfig();
		FAudioEncoderConfig* AudioConfig = &AudioConfigMinimal;

		AudioConfig->NumChannels = NumChannels;
		AudioConfig->Samplerate = SampleRate;

		Encoder->SetMinimalConfig(*AudioConfig);
	}
	UE_ENABLE_OPTIMIZATION

	// Explicit specialisation
	template class TRTSPAudioEncoder<FAudioResourceCPU>;
} // namespace UE::PixelStreamingRTSP
