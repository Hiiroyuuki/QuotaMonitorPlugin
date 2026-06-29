#include "pch.h"
#include "DeepSeekBalanceProvider.h"
#include "SecureConfigStore.h"
#include "StringHelper.h"
#include "JsonParser.h"

static std::wstring DSHash(const std::wstring& s) {
    unsigned long h = 5381;
    for (wchar_t c : s) h = ((h << 5) + h) + static_cast<unsigned long>(c);
    wchar_t buf[16]; swprintf(buf, 16, L"%08lx", h); return buf;
}

SourceKey DeepSeekBalanceProvider::BuildSourceKey(const ProviderQueryContext& ctx) const
{
    SourceKey k;
    k.providerType = 2;
    k.endpoint = L"https://api.deepseek.com/user/balance";
    k.proxyMode = ctx.proxyMode;
    // Load the DPAPI-encrypted blob (unique per key even after encryption)
    std::wstring blob = m_secureStore.LoadApiKey(ctx.slotIndex, ctx.configDir);
    k.identity = blob.empty() ? L"nokey" : DSHash(blob);
    return k;
}

// ============================================================================
// Constructor
// ============================================================================
DeepSeekBalanceProvider::DeepSeekBalanceProvider(SecureConfigStore& secureStore)
    : m_secureStore(secureStore)
{
}

// ============================================================================
// Availability
// ============================================================================
bool DeepSeekBalanceProvider::IsAvailable(const std::wstring& configDir)
{
    // Check all 8 slots — available if any has a key
    for (int i = 0; i < 8; i++)
    {
        std::wstring key = m_secureStore.LoadApiKey(i, configDir);
        if (!key.empty()) return true;
    }
    return false;
}

// ============================================================================
// Query
// ============================================================================
// Confirmed schema: DeepSeek official API docs (api-docs.deepseek.com).
// GET https://api.deepseek.com/user/balance
// Response:
// {
//   "is_available": true,
//   "balance_infos": [
//     { "currency": "CNY", "total_balance": "110.00",
//       "granted_balance": "10.00", "topped_up_balance": "100.00" }
//   ]
// }
// ============================================================================

QuotaSnapshot DeepSeekBalanceProvider::Query(HttpHelper& http, const ProviderQueryContext& ctx)
{
    QuotaSnapshot snap;
    snap.providerType = ProviderType::DeepSeek;
    snap.sourceKind   = SourceKind::AccountBalance;
    snap.status       = QueryStatus::NetworkError;

    std::wstring apiKey = m_secureStore.LoadApiKey(ctx.slotIndex, ctx.configDir);
    if (apiKey.empty())
    {
        snap.status          = QueryStatus::Unauthorized;
        snap.safeErrorCode   = 401;
        snap.safeErrorMessage = L"DeepSeek API key not configured. Add it in plugin settings.";
        snap.displayText     = L"no-key";
        return snap;
    }

    http.SetSecret(apiKey);
    http.ClearExtraHeaders();
    http.SetTimeout(ctx.timeoutMs);

    std::string body = http.GetUrl(L"https://api.deepseek.com/user/balance");
    DWORD httpStatus  = http.LastStatus();

    if (body.empty())
    {
        snap.safeErrorCode = static_cast<int>(httpStatus);
        if (httpStatus == 401 || httpStatus == 403)
        {
            snap.status          = QueryStatus::Unauthorized;
            snap.safeErrorMessage = L"DeepSeek API key rejected. Check key in plugin settings.";
        }
        else if (httpStatus == 429)
        {
            snap.status          = QueryStatus::RateLimited;
            snap.safeErrorMessage = L"DeepSeek API rate-limited.";
        }
        else
        {
            snap.status          = QueryStatus::NetworkError;
            snap.safeErrorMessage = L"Network error contacting DeepSeek API.";
        }
        snap.displayText     = StatusDisplayText(snap.status);
        return snap;
    }

    JsonValue root = JsonValue::Parse(body);
    if (!root.IsObject())
    {
        snap.status           = QueryStatus::ProviderError;
        snap.safeErrorCode    = -1;
        snap.safeErrorMessage = L"DeepSeek API response format changed.";
        snap.displayText      = L"api-err";
        return snap;
    }

    bool available = root["is_available"].IsBool() ? root["is_available"].AsBool() : true;

    const JsonValue& infos = root["balance_infos"];
    if (!infos.IsArray() || infos.AsArray().empty())
    {
        snap.status           = QueryStatus::ProviderError;
        snap.safeErrorCode    = -1;
        snap.safeErrorMessage = L"No balance info in DeepSeek response.";
        snap.displayText      = L"no-data";
        return snap;
    }

    snap.status  = available ? QueryStatus::Ready : QueryStatus::BalanceUnavailable;
    if (!available)
    {
        snap.safeErrorCode = -1;
        snap.safeErrorMessage = L"DeepSeek balance unavailable (is_available=false).";
        snap.displayText = L"low-balance";
        return snap;  // don't set everSucceeded — let scheduler keep stale state
    }
    GetLocalTime(&snap.fetchedAt);

    // One metric per currency
    std::wstring combined;
    for (size_t i = 0; i < infos.AsArray().size(); i++)
    {
        const JsonValue& bi = infos[i];
        if (!bi.IsObject()) continue;

        std::wstring cur = UTF8ToWide(bi["currency"].AsString());
        double total     = strtod(bi["total_balance"].AsString().c_str(), nullptr);
        double granted   = strtod(bi["granted_balance"].AsString().c_str(), nullptr);
        double topped    = strtod(bi["topped_up_balance"].AsString().c_str(), nullptr);

        QuotaMetric m;
        m.key             = std::wstring(L"balance_") + cur;
        m.label           = cur + L" Balance";
        m.metricKind      = MetricKind::Currency;
        m.remainingValue  = total;
        m.totalValue      = total; // no known ceiling for balances
        m.usedPercent     = 0.0;
        m.remainingPercent = 100.0;
        m.unit            = cur;
        // extra stores granular breakdown (not surfaced to UI as-is, but available)
        wchar_t eb[128];
        swprintf(eb, 128, L"granted=%.2f topped=%.2f", granted, topped);
        m.extra = eb;
        snap.metrics.push_back(m);

        wchar_t buf[64];
        swprintf(buf, 64, L"%ls%.2f", (cur == L"CNY") ? L"¥" : L"$", total);
        if (!combined.empty()) combined += L" ";
        combined += buf;
    }

    snap.displayText     = combined.empty() ? L"no-data" : combined;
    snap.displayTextPrev = snap.displayText;
    snap.everSucceeded   = true;
    return snap;
}
