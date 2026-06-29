#pragma once
#include "framework.h"
#include <chrono>

// ============================================================================
// Enums
// ============================================================================

enum class ProviderType {
    Claude = 0,
    OpenAI = 1,
    DeepSeek = 2,
    MiniMax = 3,
    GLM = 4,
    MiMo = 5,
    Gemini = 6,
    Kimi = 7
};
static constexpr int PROVIDER_COUNT = 8;
enum class SourceKind  { SubscriptionQuota = 0, AccountBalance = 1 };
enum class MetricKind  { Percentage = 0, Currency = 1, Timestamp = 2, Text = 3 };
enum class ProxyMode   { System = 0, Direct = 1, Custom = 2 };

enum class QueryStatus {
    Ready             = 0,
    Loading           = 1,
    Stale             = 2,
    Unauthorized      = 3,
    Expired           = 4,
    RateLimited       = 5,
    NetworkError      = 6,
    ProviderError     = 7,
    ProtocolError     = 8,   // HTTP 200 but JSON schema mismatch
    BalanceUnavailable= 9,   // is_available=false from DeepSeek
};

// ============================================================================
// SourceKey — stable identity for deduplication across slots
// ============================================================================
struct SourceKey {
    int         providerType = 0;   // ProviderType cast
    std::wstring identity;          // credential/account hash (never raw identity)
    std::wstring endpoint;          // stable API base URL
    int         proxyMode = 0;      // ProxyMode cast
    int         metricSelector = 0; // if different metrics need separate queries

    bool operator==(const SourceKey& o) const {
        return providerType == o.providerType && identity == o.identity
            && endpoint == o.endpoint && proxyMode == o.proxyMode
            && metricSelector == o.metricSelector;
    }
};

// std::hash specialization for SourceKey (used in unordered_map)
struct SourceKeyHash {
    size_t operator()(const SourceKey& k) const {
        size_t h = std::hash<int>()(k.providerType);
        h ^= std::hash<std::wstring>()(k.identity) + 0x9e3779b9 + (h<<6) + (h>>2);
        h ^= std::hash<std::wstring>()(k.endpoint) + 0x9e3779b9 + (h<<6) + (h>>2);
        h ^= std::hash<int>()(k.proxyMode) + 0x9e3779b9 + (h<<6) + (h>>2);
        return h;
    }
};

// ============================================================================
// DiagEntry — per-query diagnostic record (safe for log output)
// ============================================================================
struct DiagEntry {
    int         slotIndex       = 0;
    int         providerType    = 0;
    int         triggerType     = 0;  // 0=scheduled, 1=manual
    std::wstring sourceKeyHash;       // non-reversible hash of SourceKey
    int         proxyMode       = 0;
    std::wstring winHttpStage;        // "connect"/"send"/"receive"/"read"/"parse"
    DWORD       winHttpError    = 0;
    DWORD       httpStatus      = 0;
    DWORD       responseBytes   = 0;
    DWORD       startTick       = 0;
    DWORD       endTick         = 0;
    int         resultStatus    = 0;  // QueryStatus cast
    int         safeErrorCode   = 0;
};

// ============================================================================
// QuotaMetric — one measured value (e.g. "5h window utilization" or "CNY balance")
// ============================================================================
struct QuotaMetric {
    std::wstring key;             // stable machine key: "five_hour", "cny_total", etc.
    std::wstring label;           // human label: "5h utilization", "CNY Balance"
    MetricKind  metricKind = MetricKind::Percentage;

    // Percentage / ratio fields (for quotas)
    double usedPercent      = 0.0;
    double remainingPercent = 0.0;

    // Absolute value fields (for balances)
    double remainingValue   = 0.0;
    double totalValue       = 0.0;
    std::wstring unit;            // "CNY", "USD", "%", ""

    // Reset info (for quotas that reset periodically)
    SYSTEMTIME resetAt = {};

    // Opaque extra (arbitrary provider-specific string; never exposed to UI/tooltip)
    std::wstring extra;
};

// ============================================================================
// QuotaSnapshot — result of one provider query; may carry 0..N metrics
// ============================================================================
struct QuotaSnapshot {
    ProviderType providerType  = ProviderType::Claude;
    SourceKind   sourceKind   = SourceKind::SubscriptionQuota;
    QueryStatus  status       = QueryStatus::Loading;
    SYSTEMTIME   fetchedAt    = {};

    std::vector<QuotaMetric> metrics;

    int         safeErrorCode = 0;     // 0=ok, -1=network, 401, 403, 429, 500, etc.
    std::wstring safeErrorMessage;     // safe-for-display error text
    std::wstring displayText;          // pre-formatted for GetItemValueText()
    std::wstring displayTextPrev;      // last-success displayText (kept on failure)

    // True after at least one successful query
    bool everSucceeded = false;
};

// ============================================================================
// ProviderQueryContext — what the scheduler passes to each provider
// ============================================================================
struct ProviderQueryContext {
    std::wstring configDir;     // plugin config directory (for ini reads)
    int          timeoutMs = 8000;
    int          slotIndex = 0; // which slot triggered the query (for per-slot key lookup)
    int          proxyMode = 0; // ProxyMode cast (0=System)
    DiagEntry*   diag      = nullptr; // optional, fill if non-null for logging
};

// ============================================================================
// MonitorSlotConfig — persistent configuration for one slot
// ============================================================================

// Metric selector presets.
// 0=auto (provider default), 1-2=quota windows, 10-14=DeepSeek balance fields
static constexpr int METRIC_AUTO           = 0;
static constexpr int METRIC_PRIMARY_WINDOW = 1;   // 5h / short window
static constexpr int METRIC_SECONDARY_WINDOW = 2; // 7d / long window
static constexpr int METRIC_CNY_TOTAL      = 10;  // DeepSeek CNY total_balance
static constexpr int METRIC_USD_TOTAL      = 11;  // DeepSeek USD total_balance
static constexpr int METRIC_CNY_GRANTED    = 12;  // DeepSeek CNY granted_balance
static constexpr int METRIC_CNY_TOPPED     = 13;  // DeepSeek CNY topped_up_balance

// Returns a compact label for the given metric selector + provider type.
inline const wchar_t* MetricSelectorLabel(int metric, ProviderType pt)
{
    switch (metric)
    {
    case METRIC_AUTO:
        return (pt == ProviderType::Claude || pt == ProviderType::OpenAI) ? L"" : L"bal";
    case METRIC_PRIMARY_WINDOW:   return L"5h";
    case METRIC_SECONDARY_WINDOW: return L"7d";
    case METRIC_CNY_TOTAL:        return L"CNY";
    case METRIC_USD_TOTAL:        return L"USD";
    case METRIC_CNY_GRANTED:      return L"grant";
    case METRIC_CNY_TOPPED:       return L"topup";
    default:                      return L"";
    }
}

// Returns a human-readable metric description for the settings dialog.
inline const wchar_t* MetricSelectorName(int metric)
{
    switch (metric)
    {
    case METRIC_AUTO:             return L"Auto (provider default)";
    case METRIC_PRIMARY_WINDOW:   return L"Short window (5h)";
    case METRIC_SECONDARY_WINDOW: return L"Long window (7d)";
    case METRIC_CNY_TOTAL:        return L"CNY total balance";
    case METRIC_USD_TOTAL:        return L"USD total balance";
    case METRIC_CNY_GRANTED:      return L"CNY granted (free)";
    case METRIC_CNY_TOPPED:       return L"CNY topped-up";
    default:                      return L"Unknown";
    }
}

// Returns true if a metric selector is valid for a given provider type.
inline bool MetricValidFor(int metric, ProviderType pt)
{
    if (pt == ProviderType::DeepSeek || pt == ProviderType::MiniMax ||
        pt == ProviderType::GLM || pt == ProviderType::MiMo ||
        pt == ProviderType::Gemini || pt == ProviderType::Kimi)
        return metric == METRIC_AUTO || (metric >= METRIC_CNY_TOTAL && metric <= METRIC_CNY_TOPPED);
    else
        return metric == METRIC_AUTO || metric == METRIC_PRIMARY_WINDOW || metric == METRIC_SECONDARY_WINDOW;
}

inline bool ProviderUsesPlanQuota(ProviderType pt)
{
    return pt == ProviderType::Claude || pt == ProviderType::OpenAI;
}

inline bool ProviderUsesApiKey(ProviderType pt)
{
    return pt == ProviderType::DeepSeek || pt == ProviderType::MiniMax ||
           pt == ProviderType::GLM || pt == ProviderType::MiMo ||
           pt == ProviderType::Gemini || pt == ProviderType::Kimi;
}

inline double DefaultPlanWarnPercent(ProviderType) { return 30.0; }
inline double DefaultPlanCriticalPercent(ProviderType) { return 10.0; }

inline double DefaultBalanceWarnValue(ProviderType pt)
{
    switch (pt)
    {
    case ProviderType::Gemini:  return 5.0;   // USD-style billing tends to be smaller numbers
    case ProviderType::MiniMax: return 50.0;  // multimodal/audio-video workloads can drain faster
    case ProviderType::DeepSeek:return 10.0;
    case ProviderType::Kimi:    return 20.0;
    case ProviderType::GLM:     return 20.0;
    case ProviderType::MiMo:    return 20.0;
    default:                    return 20.0;
    }
}

inline double DefaultBalanceCriticalValue(ProviderType pt)
{
    switch (pt)
    {
    case ProviderType::Gemini:  return 1.0;
    case ProviderType::MiniMax: return 10.0;
    case ProviderType::DeepSeek:return 3.0;
    case ProviderType::Kimi:    return 5.0;
    case ProviderType::GLM:     return 5.0;
    case ProviderType::MiMo:    return 5.0;
    default:                    return 5.0;
    }
}

struct MonitorSlotConfig {
    int          slotIndex              = 0;      // 0..7
    bool         enabled                = false;
    std::wstring displayName;                     // e.g. "Claude 5h"
    int          providerType           = 0;      // ProviderType cast
    int          metricSelector         = METRIC_AUTO; // MetricSelectorLabel() maps to text
    int          refreshIntervalMinutes = 30;     // 0=manual only, 1..1440
    int          proxyMode              = 0;      // ProxyMode cast (0=System default)
    double       planWarnPercent        = 30.0;   // remaining percentage <= warning
    double       planCriticalPercent    = 10.0;   // remaining percentage <= critical
    double       balanceWarnValue       = 20.0;   // currency remaining <= warning
    double       balanceCriticalValue   = 5.0;    // currency remaining <= critical
    bool         darkModeHint           = false;

    // Runtime transient state (NOT persisted)
    std::wstring lastSuccessAt;
    int          lastErrorCode = 0;
};

// ============================================================================
// Helpers
// ============================================================================
inline const wchar_t* ProviderTypeName(ProviderType t)
{
    switch (t)
    {
    case ProviderType::Claude:  return L"Claude";
    case ProviderType::OpenAI:  return L"OpenAI";
    case ProviderType::DeepSeek:return L"DeepSeek";
    case ProviderType::MiniMax: return L"MiniMax";
    case ProviderType::GLM:     return L"GLM";
    case ProviderType::MiMo:    return L"MiMo";
    case ProviderType::Gemini:  return L"Gemini";
    case ProviderType::Kimi:    return L"Kimi";
    default:                    return L"Unknown";
    }
}

inline const wchar_t* StatusDisplayText(QueryStatus s)
{
    switch (s)
    {
    case QueryStatus::Ready:         return L"";
    case QueryStatus::Loading:       return L"refreshing";
    case QueryStatus::Stale:         return L"stale";
    case QueryStatus::Unauthorized:  return L"unauthorized";
    case QueryStatus::Expired:       return L"expired";
    case QueryStatus::RateLimited:   return L"rate-limited";
    case QueryStatus::NetworkError:  return L"net-error";
    case QueryStatus::ProviderError: return L"api-error";
    case QueryStatus::ProtocolError: return L"schema-err";
    case QueryStatus::BalanceUnavailable: return L"low-balance";
    default:                         return L"unknown";
    }
}

inline COLORREF StatusColor(QueryStatus s)
{
    switch (s)
    {
    case QueryStatus::Ready:         return RGB(76, 175, 80);   // green
    case QueryStatus::Loading:       return RGB(150, 150, 150); // gray
    case QueryStatus::Stale:         return RGB(255, 193, 7);   // amber
    case QueryStatus::Unauthorized:  return RGB(244, 67, 54);   // red
    case QueryStatus::Expired:       return RGB(244, 67, 54);   // red
    case QueryStatus::RateLimited:   return RGB(255, 152, 0);   // orange
    case QueryStatus::NetworkError:  return RGB(244, 67, 54);   // red
    case QueryStatus::ProviderError: return RGB(244, 67, 54);   // red
    case QueryStatus::ProtocolError:     return RGB(244, 67, 54);   // red
    case QueryStatus::BalanceUnavailable:return RGB(255, 152, 0);   // orange
    default:                             return RGB(150, 150, 150);
    }
}
