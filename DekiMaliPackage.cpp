// Package entry point for deki-mali.
#include "DekiMaliAPI.h"
#include <deki/interop/Plugin.h>

extern void DekiMaliRegisterComponents();
extern int DekiMaliGetAutoComponentCount();
extern const Deki::ComponentMeta* DekiMaliGetAutoComponentMeta(int index);

#ifdef DEKI_EDITOR

static bool s_MaliRegistered = false;

extern "C"
{
    DEKI_MALI_API int DekiMaliEnsureRegistered(void)
    {
        if (s_MaliRegistered)
        {
            return ::DekiMaliGetAutoComponentCount();
        }
        s_MaliRegistered = true;
        ::DekiMaliRegisterComponents();
        return ::DekiMaliGetAutoComponentCount();
    }

    DEKI_PLUGIN_API const char* DekiPluginGetName(void)
    {
        return "Deki Mali GPU Tools Package";
    }
    DEKI_PLUGIN_API const char* DekiPluginGetVersion(void)
    {
#ifdef DEKI_PACKAGE_VERSION
        return DEKI_PACKAGE_VERSION;
#else
        return "0.0.0-dev";
#endif
    }
    DEKI_PLUGIN_API int DekiPluginInit(void)
    {
        return 0;
    }
    DEKI_PLUGIN_API void DekiPluginShutdown(void)
    {
        s_MaliRegistered = false;
    }
    DEKI_PLUGIN_API int DekiPluginGetComponentCount(void)
    {
        return ::DekiMaliGetAutoComponentCount();
    }
    DEKI_PLUGIN_API const Deki::ComponentMeta* DekiPluginGetComponentMeta(int index)
    {
        return ::DekiMaliGetAutoComponentMeta(index);
    }
    DEKI_PLUGIN_API void DekiPluginRegisterComponents(void)
    {
        DekiMaliEnsureRegistered();
    }
}  // extern "C"

#endif  // DEKI_EDITOR
