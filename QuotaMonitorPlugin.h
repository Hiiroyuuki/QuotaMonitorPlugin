#pragma once
#include "PluginInterface.h"
#include "QuotaTypes.h"
#include "QuotaSlotItem.h"
#include "RefreshScheduler.h"
#include "SecureConfigStore.h"
#include "IQuotaProvider.h"
#include <memory>

class QuotaMonitorPlugin : public ITMPlugin
{
public:
    static QuotaMonitorPlugin& Instance();

    // ITMPlugin mandatory
    IPluginItem* GetItem(int index) override;
    void DataRequired() override;
    const wchar_t* GetInfo(PluginInfoIndex index) override;

    // ITMPlugin optional
    OptionReturn ShowOptionsDialog(void* hParent) override;
    void OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data) override;
    const wchar_t* GetTooltipInfo() override;

    // Plugin commands (right-click menu — minimal: just an "Options" entry)
    int GetCommandCount() override;
    const wchar_t* GetCommandName(int command_index) override;
    void OnPluginCommand(int command_index, void* hWnd, void* para) override;

    // --- Accessors for QuotaSlotItem ---
    MonitorSlotConfig GetSlotConfig(int slotIndex) const;
    QuotaSnapshot    GetSnapshot(int slotIndex) const;
    void ForceRefresh(int slotIndex);
    const wchar_t*   GetMetricSelectorLabel(int slotIndex) const;
    void HandleSlotClick(int slotIndex);
    void FlushDiagnostics(); // write accumulated DiagEntry ring to log file

    // Used by the settings dialog to update a single slot's config
    void SetSlotConfig(int slotIndex, const MonitorSlotConfig& cfg);

private:
    QuotaMonitorPlugin();
    ~QuotaMonitorPlugin();
    QuotaMonitorPlugin(const QuotaMonitorPlugin&) = delete;
    QuotaMonitorPlugin& operator=(const QuotaMonitorPlugin&) = delete;

    void LoadConfigs();
    void SaveConfigs();

    // --- Members ---
    QuotaMonitorSlotItem m_items[8];
    MonitorSlotConfig    m_configs[8];
    RefreshScheduler     m_scheduler;
    SecureConfigStore    m_secureStore;

    // Providers (created once when config dir is known)
    std::unique_ptr<IQuotaProvider> m_providers[PROVIDER_COUNT];

    mutable std::mutex m_mutex;
    std::wstring m_configDir;
    std::wstring m_tooltip;

    // Plugin info
    std::wstring m_name, m_desc, m_author, m_copyright, m_version, m_url;
};
