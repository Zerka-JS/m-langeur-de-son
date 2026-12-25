#include "VmrApi.h"

#if defined(_WIN32)

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winsvc.h>

#include <initializer_list>
#include <utility>

namespace c1202::vmr
{
namespace
{
// Même méthode que l'exemple officiel (vmr_client.c) : le dossier se déduit de la clé de
// désinstallation, rangée dans la vue 32 bits ou 64 bits du registre selon l'installeur.
std::wstring findInstallFolder()
{
    constexpr auto* key = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VB:Voicemeeter {17359A74-1236-5467}";
    for (const DWORD view : { DWORD { RRF_SUBKEY_WOW6464KEY }, DWORD { RRF_SUBKEY_WOW6432KEY } })
    {
        wchar_t value[MAX_PATH * 2] {};
        DWORD size = sizeof (value);
        if (RegGetValueW (HKEY_LOCAL_MACHINE, key, L"UninstallString", RRF_RT_REG_SZ | view, nullptr, value, &size) != ERROR_SUCCESS)
            continue;
        std::wstring path (value);
        if (! path.empty() && path.front() == L'"')
            path = path.substr (1, path.find (L'"', 1) - 1);
        if (const auto slash = path.find_last_of (L"\\/"); slash != std::wstring::npos)
            return path.substr (0, slash);
    }
    return {};
}

std::string toUtf8 (const std::wstring& w)
{
    const int size = WideCharToMultiByte (CP_UTF8, 0, w.data(), (int) w.size(), nullptr, 0, nullptr, nullptr);
    std::string s ((size_t) size, '\0');
    WideCharToMultiByte (CP_UTF8, 0, w.data(), (int) w.size(), s.data(), size, nullptr, nullptr);
    return s;
}

class InstalledLibrary final : public ILibrary
{
public:
    ~InstalledLibrary() override
    {
        if (module != nullptr)
            FreeLibrary (module);
    }

    bool load (const std::wstring& folder, std::string& error)
    {
        const auto path = folder + (sizeof (void*) == 8 ? L"\\VoicemeeterRemote64.dll" : L"\\VoicemeeterRemote.dll");
        // Chemin absolu et recherche limitée au dossier de la DLL : pas de détournement par le PATH.
        module = LoadLibraryExW (path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (module == nullptr)
        {
            error = "Impossible de charger " + toUtf8 (path) + " (erreur Windows " + std::to_string (GetLastError()) + ").";
            return false;
        }

        bool ok = true;
        const auto bind = [&] (auto& target, const char* name)
        {
            target = reinterpret_cast<std::remove_reference_t<decltype (target)>> (reinterpret_cast<void*> (GetProcAddress (module, name)));
            if (target == nullptr && ok)
            {
                error = std::string ("Fonction absente de la DLL Voicemeeter : ") + name + ". Mettez Voicemeeter à jour.";
                ok = false;
            }
        };
        bind (api.login, "VBVMR_Login");
        bind (api.logout, "VBVMR_Logout");
        bind (api.runVoicemeeter, "VBVMR_RunVoicemeeter");
        bind (api.getVoicemeeterType, "VBVMR_GetVoicemeeterType");
        bind (api.getVoicemeeterVersion, "VBVMR_GetVoicemeeterVersion");
        bind (api.isParametersDirty, "VBVMR_IsParametersDirty");
        bind (api.getParameterFloat, "VBVMR_GetParameterFloat");
        bind (api.getParameterStringW, "VBVMR_GetParameterStringW");
        bind (api.setParameterFloat, "VBVMR_SetParameterFloat");
        bind (api.setParameterStringW, "VBVMR_SetParameterStringW");
        bind (api.getLevel, "VBVMR_GetLevel");
        bind (api.outputGetDeviceNumber, "VBVMR_Output_GetDeviceNumber");
        bind (api.outputGetDeviceDescW, "VBVMR_Output_GetDeviceDescW");
        bind (api.inputGetDeviceNumber, "VBVMR_Input_GetDeviceNumber");
        bind (api.inputGetDeviceDescW, "VBVMR_Input_GetDeviceDescW");
        bind (api.audioCallbackRegister, "VBVMR_AudioCallbackRegister");
        bind (api.audioCallbackStart, "VBVMR_AudioCallbackStart");
        bind (api.audioCallbackStop, "VBVMR_AudioCallbackStop");
        bind (api.audioCallbackUnregister, "VBVMR_AudioCallbackUnregister");
        return ok;
    }

    const Functions& functions() const override { return api; }

private:
    HMODULE module = nullptr;
    Functions api;
};
} // namespace

std::unique_ptr<ILibrary> loadInstalledLibrary (std::string& error)
{
    const auto folder = findInstallFolder();
    if (folder.empty())
    {
        error = "Voicemeeter n'est pas installé.";
        return nullptr;
    }
    auto library = std::make_unique<InstalledLibrary>();
    return library->load (folder, error) ? std::move (library) : nullptr;
}

SystemChecks runSystemChecks()
{
    SystemChecks checks;
    const auto folder    = findInstallFolder();
    checks.installFolder = toUtf8 (folder);

    // RunVoicemeeter ne dit pas si l'édition demandée est là : il ne regarde que la clé d'installation.
    const auto anyOf = [&folder] (std::initializer_list<const wchar_t*> programs)
    {
        for (const auto* program : programs)
            if (GetFileAttributesW ((folder + L"\\" + program).c_str()) != INVALID_FILE_ATTRIBUTES)
                return true;
        return false;
    };
    const bool banana = anyOf ({ L"voicemeeterpro.exe", L"voicemeeterpro_x64.exe" });
    const bool potato = anyOf ({ L"voicemeeter8.exe", L"voicemeeter8x64.exe" });
    if (banana || potato)
    {
        checks.hasBanana = banana;
        checks.hasPotato = potato;
    }

    if (auto* manager = OpenSCManagerW (nullptr, nullptr, SC_MANAGER_CONNECT))
    {
        if (auto* service = OpenServiceW (manager, L"Audiosrv", SERVICE_QUERY_STATUS))
        {
            SERVICE_STATUS status {};
            if (QueryServiceStatus (service, &status))
                checks.audioServiceRunning = status.dwCurrentState == SERVICE_RUNNING;
            CloseServiceHandle (service);
        }
        CloseServiceHandle (manager);
    }
    return checks;
}
} // namespace c1202::vmr

#else

namespace c1202::vmr
{
std::unique_ptr<ILibrary> loadInstalledLibrary (std::string& error)
{
    error = "Voicemeeter n'existe que sous Windows.";
    return nullptr;
}
SystemChecks runSystemChecks() { return {}; }
} // namespace c1202::vmr

#endif
