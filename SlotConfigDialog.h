#pragma once
#include "QuotaTypes.h"
#include "SecureConfigStore.h"
#include <functional>

// Callbacks that the dialog uses to read/write plugin state.
struct SlotConfigCallbacks {
    std::function<MonitorSlotConfig(int)>       getConfig;
    std::function<void(int, MonitorSlotConfig)> setConfig;
    std::function<QuotaSnapshot(int)>           getSnapshot;
    std::function<SecureConfigStore&()>         getSecureStore;
    std::function<std::wstring()>               getConfigDir;
    std::function<void()>                       saveAll;
    std::function<void(int)>                    refreshNow;
};

ITMPlugin::OptionReturn ShowQuotaConfigDialog(void* hParent, SlotConfigCallbacks cb);
