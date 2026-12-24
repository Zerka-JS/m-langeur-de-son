#include "IAudioRouterBackend.h"

#if defined(_WIN32)
 #include "voicemeeter/VoicemeeterBackend.h"
#elif defined(__linux__)
 #include "linux/PipeWireJackBackend.h"
#else
 #error "Plateforme non prise en charge : Windows ou Linux uniquement."
#endif

namespace c1202
{
std::unique_ptr<IAudioRouterBackend> createPlatformBackend()
{
#if defined(_WIN32)
    return std::make_unique<VoicemeeterBackend>();
#else
    return std::make_unique<PipeWireJackBackend>();
#endif
}
} // namespace c1202
