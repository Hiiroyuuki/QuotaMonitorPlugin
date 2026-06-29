#include "pch.h"
#include "ClaudeQuotaProvider.h"
#include "StringHelper.h"
#include <cstdio>

// ============================================================================
// Credential path resolution
// ============================================================================
std::wstring ClaudeQuotaProvider::CredentialPath()
{
    wchar_t profile[MAX_PATH] = {};
    // Use USERPROFILE env var (works on all Windows versions)
    if (GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH) == 0)
        return L"";
    std::wstring path = std::wstring(profile) + L"\\.claude\\.credentials.json";
    return path;
}

bool ClaudeQuotaProvider::ReadAccessToken(std::wstring& outToken)
{
    std::wstring path = CredentialPath();
    if (path.empty()) return false;

    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    DWORD size = GetFileSize(hFile, nullptr);
    if (size == INVALID_FILE_SIZE || size == 0) { CloseHandle(hFile); return false; }

    std::string jsonStr(size, '\0');
    DWORD read = 0;
    ReadFile(hFile, &jsonStr[0], size, &read, nullptr);
    CloseHandle(hFile);
    jsonStr.resize(read);

    JsonValue root = JsonValue::Parse(jsonStr);
    if (!root.IsObject()) return false;

    const JsonValue& oauth = root["claudeAiOauth"];
    if (!oauth.IsObject()) return false;

    outToken = UTF8ToWide(oauth["accessToken"].AsString());
    return !outToken.empty();
}

// ============================================================================
// SourceKey — non-reversible identity hash for dedup
// ============================================================================
static std::wstring HashWide(const std::wstring& s)
{
    unsigned long h = 5381;
    for (wchar_t c : s) h = ((h << 5) + h) + static_cast<unsigned long>(c);
    wchar_t buf[16]; swprintf(buf, 16, L"%08lx", h);
    return buf;
}

SourceKey ClaudeQuotaProvider::BuildSourceKey(const ProviderQueryContext& ctx) const
{
    SourceKey k;
    k.providerType = 0;
    k.endpoint = L"https://api.anthropic.com/api/oauth/usage";
    k.proxyMode = ctx.proxyMode;
    std::wstring tok; ReadAccessToken(tok); k.identity = HashWide(tok);
    return k;
}

// ============================================================================
// Availability check
// ============================================================================
bool ClaudeQuotaProvider::IsAvailable(const std::wstring&)
{
    std::wstring tok;
    return ReadAccessToken(tok);
}

// ============================================================================
// Helpers
// ============================================================================
static bool ParseISO8601(const std::string& s, SYSTEMTIME& st)
{
    // Expects: "2026-01-20T12:00:00Z" or similar
    ZeroMemory(&st, sizeof(st));
    if (s.size() < 19) return false;
    st.wYear   = static_cast<WORD>(atoi(s.substr(0, 4).c_str()));
    st.wMonth  = static_cast<WORD>(atoi(s.substr(5, 2).c_str()));
    st.wDay    = static_cast<WORD>(atoi(s.substr(8, 2).c_str()));
    st.wHour   = static_cast<WORD>(atoi(s.substr(11,2).c_str()));
    st.wMinute = static_cast<WORD>(atoi(s.substr(14,2).c_str()));
    st.wSecond = static_cast<WORD>(atoi(s.substr(17,2).c_str()));
    return true;
}

std::wstring ClaudeQuotaProvider::FormatResetTime(const SYSTEMTIME& st)
{
    if (st.wYear == 0) return L"?";
    wchar_t buf[32];
    swprintf(buf, 32, L"%02d:%02d", st.wHour, st.wMinute);
    return buf;
}

QuotaMetric ClaudeQuotaProvider::ParseWindow(const JsonValue& window,
                                              const wchar_t* key, const wchar_t* label)
{
    QuotaMetric m;
    m.key        = key;
    m.label      = label;
    m.metricKind = MetricKind::Percentage;
    m.unit       = L"%";

    if (window.IsObject())
    {
        double util = window["utilization"].AsNumber();
        m.usedPercent      = util;
        m.remainingPercent = 100.0 - util;
        m.remainingValue   = m.remainingPercent;
        m.totalValue       = 100.0;

        std::string resetStr = window["resets_at"].AsString();
        if (!resetStr.empty())
            ParseISO8601(resetStr, m.resetAt);
    }
    return m;
}

// ============================================================================
// Query
// ============================================================================
// Schema source: OmniRoute PR #203 + Claude Code issue #19385 + statusline JSON.
// Confirmed fields: five_hour { utilization:int, resets_at:ISO8601 },
//                   seven_day { utilization:int, resets_at:ISO8601 },
//                   seven_day_sonnet, seven_day_opus, extra_usage (nullable).
// ============================================================================

QuotaSnapshot ClaudeQuotaProvider::Query(HttpHelper& http, const ProviderQueryContext& ctx)
{
    QuotaSnapshot snap;
    snap.providerType = ProviderType::Claude;
    snap.sourceKind   = SourceKind::SubscriptionQuota;
    snap.status       = QueryStatus::NetworkError;

    // --- Read credential (stack variable — never stored) ---
    std::wstring token;
    if (!ReadAccessToken(token))
    {
        snap.status          = QueryStatus::Unauthorized;
        snap.safeErrorCode   = 401;
        snap.safeErrorMessage = L"CLI session expired. Re-login in Claude Code: run `claude login` in terminal.";
        snap.displayText     = L"no-auth";
        snap.displayTextPrev = L"no-auth";
        return snap;
    }

    // --- Make the HTTP request -- tokens never logged/displayed ---
    http.SetSecret(token);
    http.ClearExtraHeaders();
    http.AddExtraHeader(L"User-Agent: ClaudeCodeCLI/1.0");
    http.AddExtraHeader(L"anthropic-beta: oauth-2025-04-20");
    http.AddExtraHeader(L"Accept: application/json");
    http.SetTimeout(ctx.timeoutMs);

    // Use GetUrl for HTTPS support
    std::string body = http.GetUrl(L"https://api.anthropic.com/api/oauth/usage");
    DWORD httpStatus = http.LastStatus();

    // (No token in scope after this block — http.SetSecret on next call overwrites it)

    if (body.empty())
    {
        snap.safeErrorCode = static_cast<int>(httpStatus);
        if (httpStatus == 401 || httpStatus == 403)
        {
            snap.status          = QueryStatus::Expired;
            snap.safeErrorMessage = L"CLI session expired. Re-login in Claude Code: run `claude login`.";
        }
        else if (httpStatus == 429)
        {
            snap.status          = QueryStatus::RateLimited;
            snap.safeErrorMessage = L"Claude API rate-limited. Wait a few minutes.";
        }
        else
        {
            snap.status = QueryStatus::NetworkError;
            wchar_t buf[128];
            if (httpStatus > 0)
                swprintf(buf, 128, L"Network error contacting Claude API (HTTP %lu).", httpStatus);
            else
                swprintf(buf, 128, L"Network error contacting Claude API. Check network/TLS.");
            snap.safeErrorMessage = buf;
        }
        snap.displayText     = StatusDisplayText(snap.status);
        return snap;
    }

    // --- Parse ---
    JsonValue root = JsonValue::Parse(body);
    if (!root.IsObject())
    {
        snap.status           = QueryStatus::ProviderError;
        snap.safeErrorCode    = -1;
        snap.safeErrorMessage = L"Claude API response format changed.";
        snap.displayText      = L"api-err";
        return snap;
    }

    snap.status     = QueryStatus::Ready;
    snap.fetchedAt  = {}; GetLocalTime(&snap.fetchedAt);

    // Build metrics for each rate-limit window
    snap.metrics.push_back(ParseWindow(root["five_hour"], L"five_hour", L"5h utilization"));
    snap.metrics.push_back(ParseWindow(root["seven_day"], L"seven_day", L"7day utilization"));

    // Pre-format displayText from the primary metric (first = 5h)
    if (!snap.metrics.empty())
    {
        auto& m = snap.metrics[0];
        wchar_t buf[64];
        swprintf(buf, 64, L"%.0f%% %s", m.usedPercent, FormatResetTime(m.resetAt).c_str());
        snap.displayText = buf;
    }
    else
    {
        snap.displayText = L"no-metrics";
    }
    snap.displayTextPrev = snap.displayText;
    snap.everSucceeded   = true;

    return snap;
}
