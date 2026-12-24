// Faux plugins VST3 défaillants, pour vérifier que l'analyse leur survit. Aucun SDK nécessaire :
// ils tombent dès l'initialisation du module.
#include <chrono>
#include <cstdlib>
#include <thread>

#if defined(_WIN32)
 #define EXPORT extern "C" __declspec (dllexport)
#else
 #define EXPORT extern "C" __attribute__ ((visibility ("default")))
#endif

static bool misbehave()
{
#if C1202_HANG
    std::this_thread::sleep_for (std::chrono::minutes (10));
#else
    std::abort();
#endif
    return false;
}

#if defined(_WIN32)
EXPORT bool InitDll() { return misbehave(); }
EXPORT bool ExitDll() { return true; }
#else
EXPORT bool ModuleEntry (void*) { return misbehave(); }
EXPORT bool ModuleExit() { return true; }
#endif
EXPORT void* GetPluginFactory() { return nullptr; }
