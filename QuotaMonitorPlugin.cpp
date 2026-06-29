#include "pch.h"
#include "QuotaMonitorPlugin.h"
#include "ClaudeQuotaProvider.h"
#include "OpenAICodexQuotaProvider.h"
#include "DeepSeekBalanceProvider.h"
#include "ApiKeyBalanceProvider.h"
#include "SlotConfigDialog.h"
#include <algorithm>

// ============================================================================
// Singleton
// ============================================================================
QuotaMonitorPlugin& QuotaMonitorPlugin::Instance()
{
    static QuotaMonitorPlugin inst;
    return inst;
}

QuotaMonitorPlugin::QuotaMonitorPlugin()
{
    m_name    = L"AI Quota Monitor";
    m_desc    = L"Displays API quota, balance, and usage for Claude, OpenAI Codex, and DeepSeek in the taskbar.";
    m_author  = L"TrafficMonitor Plugin";
    m_copyright = L"MIT";
    m_version = L"1.0.0";
    m_url     = L"";

    // Init 8 fixed slot items
    for (int i = 0; i < 8; i++)
    {
        m_items[i].Init(i, this);
        m_configs[i].slotIndex = i;
    }
}

QuotaMonitorPlugin::~QuotaMonitorPlugin()
{
    m_scheduler.Shutdown();
}

// ============================================================================
// ITMPlugin mandatory
// ============================================================================
IPluginItem* QuotaMonitorPlugin::GetItem(int index)
{
    if (index >= 0 && index < 8)
        return &m_items[index];
    return nullptr;
}

void QuotaMonitorPlugin::DataRequired()
{
    // Feed current configs and providers to the scheduler.
    // The scheduler will check expiry and spawn background threads as needed.
    // This call returns immediately (O(1)) — no HTTP blocking.
    IQuotaProvider* provs[PROVIDER_COUNT] = {};
    for (int i = 0; i < PROVIDER_COUNT; i++)
        provs[i] = m_providers[i].get();
    m_scheduler.Tick(m_configs, provs, m_configDir);

    // Flush diagnostic log every ~30 ticks (~60s)
    static int tickCount = 0;
    if (++tickCount >= 30) { tickCount = 0; FlushDiagnostics(); }
}

const wchar_t* QuotaMonitorPlugin::GetInfo(PluginInfoIndex index)
{
    switch (index)
    {
    case TMI_NAME:        return m_name.c_str();
    case TMI_DESCRIPTION: return m_desc.c_str();
    case TMI_AUTHOR:      return m_author.c_str();
    case TMI_COPYRIGHT:   return m_copyright.c_str();
    case TMI_VERSION:     return m_version.c_str();
    case TMI_URL:         return m_url.c_str();
    default:              return L"";
    }
}

// ============================================================================
// ITMPlugin optional
// ============================================================================
ITMPlugin::OptionReturn QuotaMonitorPlugin::ShowOptionsDialog(void* hParent)
{
    SlotConfigCallbacks cb;
    cb.getConfig    = [this](int i) { return this->GetSlotConfig(i); };
    cb.setConfig    = [this](int i, MonitorSlotConfig c) { this->SetSlotConfig(i, c); };
    cb.getSnapshot  = [this](int i) { return this->GetSnapshot(i); };
    cb.getSecureStore= [this]() -> SecureConfigStore& { return this->m_secureStore; };
    cb.getConfigDir = [this]() { return this->m_configDir; };
    cb.saveAll      = [this]() { this->SaveConfigs(); };
    cb.refreshNow   = [this](int i) { this->ForceRefresh(i); };
    return ShowQuotaConfigDialog(hParent, cb);
}

void QuotaMonitorPlugin::OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data)
{
    if (index == EI_CONFIG_DIR && data)
    {
        m_configDir = data;
        LoadConfigs();

        // Create providers now that we know the config directory
        m_providers[0] = std::make_unique<ClaudeQuotaProvider>();
        m_providers[1] = std::make_unique<OpenAICodexQuotaProvider>();
        m_providers[2] = std::make_unique<DeepSeekBalanceProvider>(m_secureStore);
        m_providers[3] = std::make_unique<ApiKeyBalanceProvider>(ProviderType::MiniMax, m_secureStore);
        m_providers[4] = std::make_unique<ApiKeyBalanceProvider>(ProviderType::GLM, m_secureStore);
        m_providers[5] = std::make_unique<ApiKeyBalanceProvider>(ProviderType::MiMo, m_secureStore);
        m_providers[6] = std::make_unique<ApiKeyBalanceProvider>(ProviderType::Gemini, m_secureStore);
        m_providers[7] = std::make_unique<ApiKeyBalanceProvider>(ProviderType::Kimi, m_secureStore);
    }
}

const wchar_t* QuotaMonitorPlugin::GetTooltipInfo()
{
    std::wostringstream tip;
    tip << L"AI Quota Monitor\r\n";
    int active = 0;
    for (int i = 0; i < 8; i++)
    {
        if (!m_configs[i].enabled) continue;
        active++;
        QuotaSnapshot snap = m_scheduler.GetSnapshot(i);

        // Summary line: compact provider + metric
        const wchar_t* metricLabel = MetricSelectorLabel(m_configs[i].metricSelector,
                                                          snap.providerType);
        tip << ProviderTypeName(snap.providerType)
            << L" " << (metricLabel ? metricLabel : L"") << L"  "
            << snap.displayText;
        if (snap.status != QueryStatus::Ready)
            tip << L" [" << StatusDisplayText(snap.status) << L"]";
        tip << L"\r\n";

        // Detailed metrics
        for (const auto& m : snap.metrics)
        {
            tip << L"  " << m.label << L": ";
            if (m.metricKind == MetricKind::Currency)
                tip << m.remainingValue << L" " << m.unit;
            else
                tip << (int)m.usedPercent << L"% used";
            if (m.resetAt.wYear != 0)
            { wchar_t rt[40]; swprintf(rt, 40, L", resets %04d-%02d-%02d %02d:%02d",
                m.resetAt.wYear, m.resetAt.wMonth, m.resetAt.wDay,
                m.resetAt.wHour, m.resetAt.wMinute);
                tip << rt; }
            tip << L"\r\n";
        }
        // Extra (only for tooltip; DeepSeek granted/topped breakdown)
        if (snap.sourceKind == SourceKind::AccountBalance)
        {
            for (const auto& m : snap.metrics)
                if (!m.extra.empty())
                    tip << L"  " << m.extra << L"\r\n";
        }
    }
    if (active == 0)
        tip << L"(No slots configured. Right-click → Options to set up.)\r\n";
    tip << L"\r\nClick a slot to force refresh.";
    m_tooltip = tip.str();
    return m_tooltip.c_str();
}

// ============================================================================
// Plugin commands — minimal static right-click menu
// ============================================================================
int QuotaMonitorPlugin::GetCommandCount() { return 1; }

const wchar_t* QuotaMonitorPlugin::GetCommandName(int command_index)
{
    if (command_index == 0) return L"AI Quota Monitor Options…";
    return L"";
}

void QuotaMonitorPlugin::OnPluginCommand(int command_index, void* hWnd, void* para)
{
    if (command_index == 0) ShowOptionsDialog(hWnd);
}

// ============================================================================
// Accessors for slot items
// ============================================================================
MonitorSlotConfig QuotaMonitorPlugin::GetSlotConfig(int slotIndex) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (slotIndex >= 0 && slotIndex < 8) return m_configs[slotIndex];
    MonitorSlotConfig empty; empty.slotIndex = slotIndex; empty.enabled = false; return empty;
}

QuotaSnapshot QuotaMonitorPlugin::GetSnapshot(int slotIndex) const
{
    return m_scheduler.GetSnapshot(slotIndex);
}

void QuotaMonitorPlugin::ForceRefresh(int slotIndex)
{
    m_scheduler.ForceRefresh(slotIndex);
    DataRequired();
}

const wchar_t* QuotaMonitorPlugin::GetMetricSelectorLabel(int slotIndex) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (slotIndex < 0 || slotIndex >= 8) return L"";
    const auto& cfg = m_configs[slotIndex];
    ProviderType pt = static_cast<ProviderType>(std::clamp(cfg.providerType, 0, PROVIDER_COUNT - 1));
    return MetricSelectorLabel(cfg.metricSelector, pt);
}

void QuotaMonitorPlugin::HandleSlotClick(int slotIndex)
{
    ForceRefresh(slotIndex);
}

void QuotaMonitorPlugin::SetSlotConfig(int slotIndex, const MonitorSlotConfig& cfg)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (slotIndex >= 0 && slotIndex < 8)
        m_configs[slotIndex] = cfg;
}

// ============================================================================
// Config persistence — ini file (plain settings, NO secrets)
// DeepSeek API keys use SecureConfigStore (DPAPI), NOT stored here.
// ============================================================================
static std::wstring IniPath(const std::wstring& configDir)
{
    return configDir + L"\\AIQuotaMonitor.ini";
}

static double ReadProfileDouble(const wchar_t* section, const wchar_t* key, double def,
                                const std::wstring& path)
{
    wchar_t fallback[32];
    swprintf(fallback, 32, L"%.2f", def);
    wchar_t buf[64] = {};
    GetPrivateProfileStringW(section, key, fallback, buf, 64, path.c_str());
    return _wtof(buf);
}

static void WriteProfileDouble(const wchar_t* section, const wchar_t* key, double value,
                               const std::wstring& path)
{
    wchar_t buf[32];
    swprintf(buf, 32, L"%.2f", value);
    WritePrivateProfileStringW(section, key, buf, path.c_str());
}

void QuotaMonitorPlugin::LoadConfigs()
{
    std::wstring path = IniPath(m_configDir);
    std::lock_guard<std::mutex> lock(m_mutex);

    for (int i = 0; i < 8; i++)
    {
        wchar_t sec[32]; swprintf(sec, 32, L"Slot%d", i);
        m_configs[i].slotIndex             = i;
        m_configs[i].enabled               = GetPrivateProfileIntW(sec, L"Enabled", 0, path.c_str()) != 0;
        m_configs[i].providerType          = std::clamp(static_cast<int>(GetPrivateProfileIntW(sec, L"ProviderType", 0, path.c_str())), 0, PROVIDER_COUNT - 1);
        m_configs[i].metricSelector        = GetPrivateProfileIntW(sec, L"MetricSelector", 0, path.c_str());
        m_configs[i].refreshIntervalMinutes= GetPrivateProfileIntW(sec, L"RefreshMinutes", 30, path.c_str());
        m_configs[i].proxyMode              = GetPrivateProfileIntW(sec, L"ProxyMode", 0, path.c_str());
        ProviderType pt = static_cast<ProviderType>(m_configs[i].providerType);
        m_configs[i].planWarnPercent        = ReadProfileDouble(sec, L"PlanWarnPercent", DefaultPlanWarnPercent(pt), path);
        m_configs[i].planCriticalPercent    = ReadProfileDouble(sec, L"PlanCriticalPercent", DefaultPlanCriticalPercent(pt), path);
        m_configs[i].balanceWarnValue       = ReadProfileDouble(sec, L"BalanceWarnValue", DefaultBalanceWarnValue(pt), path);
        m_configs[i].balanceCriticalValue   = ReadProfileDouble(sec, L"BalanceCriticalValue", DefaultBalanceCriticalValue(pt), path);

        wchar_t nameBuf[128] = {};
        GetPrivateProfileStringW(sec, L"DisplayName", L"", nameBuf, 128, path.c_str());
        m_configs[i].displayName = nameBuf;
    }
}

void QuotaMonitorPlugin::SaveConfigs()
{
    std::wstring path = IniPath(m_configDir);
    std::lock_guard<std::mutex> lock(m_mutex);

    for (int i = 0; i < 8; i++)
    {
        wchar_t sec[32]; swprintf(sec, 32, L"Slot%d", i);
        WritePrivateProfileStringW(sec, L"Enabled",    m_configs[i].enabled ? L"1" : L"0", path.c_str());
        WritePrivateProfileStringW(sec, L"ProviderType",std::to_wstring(m_configs[i].providerType).c_str(), path.c_str());
        WritePrivateProfileStringW(sec, L"MetricSelector",std::to_wstring(m_configs[i].metricSelector).c_str(), path.c_str());
        WritePrivateProfileStringW(sec, L"RefreshMinutes",std::to_wstring(m_configs[i].refreshIntervalMinutes).c_str(), path.c_str());
        WritePrivateProfileStringW(sec, L"DisplayName", m_configs[i].displayName.c_str(), path.c_str());
        WritePrivateProfileStringW(sec, L"ProxyMode", std::to_wstring(m_configs[i].proxyMode).c_str(), path.c_str());
        WriteProfileDouble(sec, L"PlanWarnPercent", m_configs[i].planWarnPercent, path);
        WriteProfileDouble(sec, L"PlanCriticalPercent", m_configs[i].planCriticalPercent, path);
        WriteProfileDouble(sec, L"BalanceWarnValue", m_configs[i].balanceWarnValue, path);
        WriteProfileDouble(sec, L"BalanceCriticalValue", m_configs[i].balanceCriticalValue, path);
    }
}

// ============================================================================
// FlushDiagnostics — write diagnostic ring buffer to log file
// ============================================================================
void QuotaMonitorPlugin::FlushDiagnostics()
{
    std::vector<DiagEntry> entries = m_scheduler.DrainDiagLog();
    if (entries.empty() || m_configDir.empty()) return;

    std::wstring logPath = m_configDir + L"\\QuotaMonitor_diag.log";
    FILE* f = _wfopen(logPath.c_str(), L"ab");
    if (!f) return;

    for (const auto& e : entries)
    {
        DWORD elapsed = (e.endTick > e.startTick) ? (e.endTick - e.startTick) : 0;
        fprintf(f,
            "slot=%d prov=%d trig=%d keyHash=%ls proxy=%d stage=%ls "
            "winErr=%lu http=%lu rspBytes=%lu elapsed=%lums "
            "result=%d safeErr=%d\n",
            e.slotIndex, e.providerType, e.triggerType,
            e.sourceKeyHash.c_str(), e.proxyMode,
            e.winHttpStage.c_str(), e.winHttpError, e.httpStatus,
            e.responseBytes, elapsed,
            e.resultStatus, e.safeErrorCode);
    }
    fclose(f);
}
