#pragma once

#include "Audio/AudioConfig.h" // EAudioCodec
#include "Audio/Resources/AudioResourceCPU.h"
#include "Audio/AudioEncoder.h"
#include "Audio/AudioPacket.h"
#include "Audio/Encoders/Configs/AudioEncoderConfigAAC.h"
#include "Misc/Optional.h"

namespace UE::PixelStreamingRTSP
{
	// Creates the audio encoder for the codec selected by PixelStreamingRTSP.AudioCodec (AAC or Opus).
	TSharedPtr<class IRTSPAudioEncoder> CreateAudioEncoder();

	class IRTSPAudioEncoder
	{
	public:
		virtual ~IRTSPAudioEncoder() = default;

		virtual void Encode(const int16_t* AudioData, int32 NumSamples, int32 NumChannels, const int32 SampleRate) = 0;

		// The codec this encoder emits, so the streamer knows how to packetize and describe it in the SDP.
		virtual EAudioCodec GetCodec() const = 0;

		DECLARE_TS_MULTICAST_DELEGATE_ThreeParams(FOnEncodedAudio, FAudioPacket&, int32, const int32)
			FOnEncodedAudio OnEncodedAudio;
	};

	template <std::derived_from<FAudioResource> TAudioResource>
	class TRTSPAudioEncoder : public IRTSPAudioEncoder
	{
	public:
		explicit TRTSPAudioEncoder(EAudioCodec InCodec);
		virtual ~TRTSPAudioEncoder() = default;

		virtual void Encode(const int16_t* AudioData, int32 NumSamples, int32 NumChannels, const int32 SampleRate) override;

		virtual EAudioCodec GetCodec() const override { return Codec; }

	private:
		void UpdateConfig(int32 NumChannels, const int32 SampleRate);

	private:
		TSharedPtr<TAudioEncoder<FAudioResourceCPU>> Encoder;

		// The codec selected at construction.
		EAudioCodec Codec = EAudioCodec::AAC;

		// Samples per channel in each encoded frame, used to derive a uniform sample-accurate PTS.
		// AAC-LC emits 1024; Opus depends on its configured frame size (e.g. 960 for 20ms @ 48kHz).
		uint64 SamplesPerFrame = 1024;

		// Running count of emitted frames, used to derive a uniform sample-accurate PTS.
		uint64 FrameCount = 0;

		// Wall-clock time (ms) of the first encoded audio, so audio shares a time base with
		// video (DtsOffset is shared between the two in the streamer).
		TOptional<uint64> AudioStartMs;
	};
} // namespace UE::PixelStreamingRTSP
