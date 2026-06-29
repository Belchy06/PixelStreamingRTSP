#include "UtilsCore.h"
#include "Logging.h"
#include "Streamer.h"

namespace UE::PixelStreamingRTSP
{
	class FPixelStreamingRTSPModule : public IModuleInterface
	{
	public:
		// Begin IModuleInterface
		virtual void StartupModule() override
		{
			if (!UE::PixelStreaming2::IsStreamingSupported())
			{
				UE_LOGFMT(LogPixelStreamingRTSP, Error, "Pixel Streaming RTSP plugin is not supported on this platform.");
				return;
			}
		}

		virtual void ShutdownModule() override
		{
		}
		// End IModuleInterface

	private:
		FRTSPStreamerFactory StreamerFactory;
	};
}

IMPLEMENT_MODULE(UE::PixelStreamingRTSP::FPixelStreamingRTSPModule, PixelStreamingRTSP);
