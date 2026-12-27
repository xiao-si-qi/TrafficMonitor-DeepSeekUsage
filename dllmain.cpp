#include "Plugin.h"
#include <windows.h>

HMODULE g_hModule = nullptr;
static CDeepSeekPlugin* g_plugin = nullptr;

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved)
{
    switch (ul_reason_for_call)
    {
    case DLL_PROCESS_ATTACH:
        g_hModule = hModule;
        DisableThreadLibraryCalls(hModule);
        break;
    case DLL_PROCESS_DETACH:
        if (g_plugin != nullptr)
            g_plugin->Shutdown(lpReserved != nullptr);
        break;
    default:
        break;
    }
    return TRUE;
}

extern "C" __declspec(dllexport) ITMPlugin* TMPluginGetInstance()
{
    g_plugin = &CDeepSeekPlugin::Instance();
    return g_plugin;
}
