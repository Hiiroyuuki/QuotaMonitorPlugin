#include "pch.h"
#include "ApiKeyBalanceProvider.h"
#include "StringHelper.h"
#include "JsonParser.h"

namespace {

static std::wstring HashSecret(const std::wstring& s)
{
    unsigned long h = 5381;
    for (wchar_t c : s)
        h = ((h << 5) + h) + static_cast<unsigned long>(c);
    wchar_t buf[16];
    swprintf(buf, 16, L"%08lx", h);
    return buf;
}

static std::wstring EndpointForProvider(ProviderType type)
{
    switch (type)
    {
    case ProviderType::Kimi:
        return L"https://api.moonshot.cn/v1/users/me/balance";
    case ProviderType::Gemini:
        return L"https://generativelanguage.googleapis.com/v1beta/models";
    case ProviderType::MiniMax:
        return L"https://api.minimax.chat/v1/models";
    case ProviderType::GLM:
        return L"https://open.bigmodel.cn/api/paas/v4/models";
    case ProviderType::MiMo:
        return L"https://mimo.mi.com";
    default:
        return L"";
    }
}

static double JsonNumberOrString(const JsonValue& value)
{
    if (value.IsNumber()) return value.AsNumber();
    if (value.IsString()) return strtod(value.AsString().c_str(), nullptr);
    return 0.0;
}

static std::wstring CurrencyUnitForProvider(ProviderType type)
{
    return (type == ProviderType::Gemini) ? L"USD" : L"CNY";
}

static std::wstring CurrencyPrefix(const std::wstring& unit)
{
    if (unit == L"CNY") return L"¥";
    if (unit == L"USD") return L"$";
    return unit + L" ";
}

} // namespace

ApiKeyBalanceProvider::ApiKeyBalanceProvider(ProviderType type, SecureConfigStore& secureStore)
    : m_type(type), m_secureStore(secureStore)
{
}

bool ApiKeyBalanceProvider::IsAvailable(const std::wstring& configDir)
{
    for (int i = 0; i < 8; i++)
    {
        if (!m_secureStore.LoadApiKey(i, configDir).empty())
            return true;
    }
    return false;
}

std::wstring ApiKeyBalanceProvider::SourceLabel() const
{
    return ProviderTypeName(m_type);
}

SourceKey ApiKeyBalanceProvider::BuildSourceKey(const ProviderQueryContext& ctx) const
{
    SourceKey key;
    key.providerType = static_cast<int>(m_type);
    key.endpoint = EndpointForProvider(m_type);
    key.proxyMode = ctx.proxyMode;
    std::wstring apiKey = m_secureStore.LoadApiKey(ctx.slotIndex, ctx.configDir);
    key.identity = apiKey.empty() ? L"nokey" : HashSecret(apiKey);
    return key;
}

QuotaSnapshot ApiKeyBalanceProvider::Query(HttpHelper& http, const ProviderQueryContext& ctx)
{
    std::wstring apiKey = m_secureStore.LoadApiKey(ctx.slotIndex, ctx.configDir);
    if (apiKey.empty())
    {
        QuotaSnapshot snap;
        snap.providerType = m_type;
        snap.sourceKind = SourceKind::AccountBalance;
        snap.status = QueryStatus::Unauthorized;
        snap.safeErrorCode = 401;
        snap.safeErrorMessage = std::wstring(ProviderTypeName(m_type)) + L" API key not configured.";
        snap.displayText = L"no-key";
        return snap;
    }

    if (m_type == ProviderType::Kimi)
        return QueryKimi(http, ctx, apiKey);

    return QueryNoPublicBalance(ctx);
}

QuotaSnapshot ApiKeyBalanceProvider::QueryKimi(HttpHelper& http, const ProviderQueryContext& ctx,
                                               const std::wstring& apiKey)
{
    QuotaSnapshot snap;
    snap.providerType = ProviderType::Kimi;
    snap.sourceKind = SourceKind::AccountBalance;
    snap.status = QueryStatus::NetworkError;

    http.SetSecret(apiKey);
    http.ClearExtraHeaders();
    http.AddExtraHeader(L"Accept: application/json");
    http.SetTimeout(ctx.timeoutMs);

    std::string body = http.GetUrl(L"https://api.moonshot.cn/v1/users/me/balance");
    DWORD httpStatus = http.LastStatus();
    if (body.empty())
    {
        snap.safeErrorCode = static_cast<int>(httpStatus);
        if (httpStatus == 401 || httpStatus == 403)
        {
            snap.status = QueryStatus::Unauthorized;
            snap.safeErrorMessage = L"Kimi API key rejected. Check key in plugin settings.";
        }
        else if (httpStatus == 429)
        {
            snap.status = QueryStatus::RateLimited;
            snap.safeErrorMessage = L"Kimi API rate-limited.";
        }
        else
        {
            snap.status = QueryStatus::NetworkError;
            snap.safeErrorMessage = L"Network error contacting Kimi balance API.";
        }
        snap.displayText = StatusDisplayText(snap.status);
        return snap;
    }

    JsonValue root = JsonValue::Parse(body);
    if (!root.IsObject())
    {
        snap.status = QueryStatus::ProtocolError;
        snap.safeErrorCode = -1;
        snap.safeErrorMessage = L"Kimi balance API response format changed.";
        snap.displayText = L"schema-err";
        return snap;
    }

    const JsonValue& data = root["data"];
    if (!data.IsObject())
    {
        snap.status = QueryStatus::ProtocolError;
        snap.safeErrorCode = -1;
        snap.safeErrorMessage = L"Kimi balance API returned no data object.";
        snap.displayText = L"schema-err";
        return snap;
    }

    double available = JsonNumberOrString(data["available_balance"]);
    double cash = JsonNumberOrString(data["cash_balance"]);
    double voucher = JsonNumberOrString(data["voucher_balance"]);

    QuotaMetric metric;
    metric.key = L"balance_kimi";
    metric.label = L"Kimi balance";
    metric.metricKind = MetricKind::Currency;
    metric.remainingValue = available;
    metric.totalValue = available;
    metric.remainingPercent = 100.0;
    metric.unit = L"CNY";
    wchar_t extra[128];
    swprintf(extra, 128, L"cash=%.2f voucher=%.2f", cash, voucher);
    metric.extra = extra;
    snap.metrics.push_back(metric);

    wchar_t buf[64];
    swprintf(buf, 64, L"¥%.2f", available);
    snap.displayText = buf;
    snap.displayTextPrev = snap.displayText;
    snap.status = QueryStatus::Ready;
    snap.everSucceeded = true;
    GetLocalTime(&snap.fetchedAt);
    return snap;
}

QuotaSnapshot ApiKeyBalanceProvider::QueryNoPublicBalance(const ProviderQueryContext&)
{
    QuotaSnapshot snap;
    snap.providerType = m_type;
    snap.sourceKind = SourceKind::AccountBalance;
    snap.status = QueryStatus::Ready;
    snap.safeErrorCode = 0;
    snap.safeErrorMessage = std::wstring(ProviderTypeName(m_type)) +
        L" does not expose a stable public balance endpoint. API key is stored for this slot.";

    QuotaMetric metric;
    metric.key = L"provider_status";
    metric.label = std::wstring(ProviderTypeName(m_type)) + L" status";
    metric.metricKind = MetricKind::Text;
    metric.unit = CurrencyUnitForProvider(m_type);
    metric.extra = L"no-public-balance-api";
    snap.metrics.push_back(metric);

    snap.displayText = L"no balance API";
    snap.displayTextPrev = snap.displayText;
    snap.everSucceeded = true;
    GetLocalTime(&snap.fetchedAt);
    return snap;
}
