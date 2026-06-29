#include "pch.h"
#include "OpenAICodexQuotaProvider.h"
#include "StringHelper.h"
#include <cstdio>
#include <cstdlib>
#include <ctime>

// ============================================================================
// Credential path resolution
// ============================================================================
std::wstring OpenAICodexQuotaProvider::CredentialPath()
{
    wchar_t profile[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH) == 0)
        return L"";
    return std::wstring(profile) + L"\\.codex\\auth.json";
}

bool OpenAICodexQuotaProvider::ReadAccessToken(std::wstring& outToken)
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

    const JsonValue& tokens = root["tokens"];
    if (!tokens.IsObject()) return false;

    outToken = UTF8ToWide(tokens["access_token"].AsString());
    return !outToken.empty();
}

// ============================================================================
// Helpers — time parsing
// ============================================================================

static void FillSystemTimeFromTm(const tm& t, SYSTEMTIME& st)
{
    st.wYear   = static_cast<WORD>(t.tm_year + 1900);
    st.wMonth  = static_cast<WORD>(t.tm_mon + 1);
    st.wDay    = static_cast<WORD>(t.tm_mday);
    st.wHour   = static_cast<WORD>(t.tm_hour);
    st.wMinute = static_cast<WORD>(t.tm_min);
    st.wSecond = static_cast<WORD>(t.tm_sec);
}

static bool UnixSecondsToLocalSystemTime(time_t ts, SYSTEMTIME& st)
{
    if (ts <= 0) return false;
    struct tm local;
    if (localtime_s(&local, &ts) != 0) return false;
    ZeroMemory(&st, sizeof(st));
    FillSystemTimeFromTm(local, st);
    return true;
}

static bool UtcSystemTimeToLocal(SYSTEMTIME& st)
{
    FILETIME utcFt;
    FILETIME localFt;
    if (!SystemTimeToFileTime(&st, &utcFt)) return false;
    if (!FileTimeToLocalFileTime(&utcFt, &localFt)) return false;
    return FileTimeToSystemTime(&localFt, &st) != FALSE;
}

// Parse an ISO8601 string like "2026-06-29T16:30:00Z" into SYSTEMTIME.
// Returns false if the string doesn't match.
static bool ParseISO8601(const std::string& s, SYSTEMTIME& st)
{
    ZeroMemory(&st, sizeof(st));
    if (s.size() < 19) return false;
    st.wYear   = static_cast<WORD>(atoi(s.substr(0, 4).c_str()));
    st.wMonth  = static_cast<WORD>(atoi(s.substr(5, 2).c_str()));
    st.wDay    = static_cast<WORD>(atoi(s.substr(8, 2).c_str()));
    st.wHour   = static_cast<WORD>(atoi(s.substr(11,2).c_str()));
    st.wMinute = static_cast<WORD>(atoi(s.substr(14,2).c_str()));
    st.wSecond = static_cast<WORD>(atoi(s.substr(17,2).c_str()));
    if (s.size() >= 20 && s[19] == 'Z')
        return UtcSystemTimeToLocal(st);
    return true;
}

// Convert a reset_at value (JSON string or number) to local SYSTEMTIME.
// Tries: 1) numeric string → Unix timestamp  2) ISO8601 string  3) JSON number.
// Returns true if conversion succeeded, false if unknown format.
static bool ParseResetAt(const JsonValue& val, SYSTEMTIME& outSt)
{
    ZeroMemory(&outSt, sizeof(outSt));

    // If it's a JSON number (double, but used as integer unix seconds)
    if (val.IsNumber())
    {
        time_t ts = static_cast<time_t>(val.AsInt());
        return UnixSecondsToLocalSystemTime(ts, outSt);
    }
    // If it's a string
    if (val.IsString())
    {
        std::string s = val.AsString();
        if (s.empty()) return false;
        // Try numeric string → Unix timestamp
        char* end = nullptr;
        long long ts = strtoll(s.c_str(), &end, 10);
        if (end && *end == '\0' && ts > 0)
        {
            return UnixSecondsToLocalSystemTime(static_cast<time_t>(ts), outSt);
        }
        // Try ISO8601
        return ParseISO8601(s, outSt);
    }
    return false;
}

// Try reset_after_seconds as an alternative when reset_at is missing or invalid.
// This is a number of seconds from now.
static bool ParseResetAfterSeconds(const JsonValue& val, SYSTEMTIME& outSt)
{
    if (!val.IsNumber() && !val.IsString()) return false;
    long long secs = static_cast<long long>(val.AsInt());
    if (secs <= 0) return false;
    time_t now = time(nullptr);
    time_t resetTime = now + static_cast<time_t>(secs);
    return UnixSecondsToLocalSystemTime(resetTime, outSt);
}

// Format a SYSTEMTIME for display. Returns empty string if time is zero.
static std::wstring FormatResetTime(const SYSTEMTIME& st)
{
    if (st.wYear == 0) return L"";
    wchar_t buf[32];
    swprintf(buf, 32, L"%02d:%02d", st.wHour, st.wMinute);
    return buf;
}

// ============================================================================
// ParseWindow — returns true if the window has a valid used_percent
// ============================================================================
// Expected JSON shape per Codex CLI's actual response:
//   primary_window: {
//     "used_percent": <number 0-100>,
//     "limit_window_seconds": <int>,    // optional, e.g. 18000 = 5h
//     "reset_at": <unix-seconds int>    // optional
//   }
// ============================================================================
bool OpenAICodexQuotaProvider::ParseWindow(const JsonValue& win,
                                            const wchar_t* key,
                                            const wchar_t* label,
                                            QuotaMetric& out)
{
    out.key        = key;
    out.label      = label;
    out.metricKind = MetricKind::Percentage;
    out.unit       = L"%";

    if (!win.IsObject()) return false;

    // --- used_percent (required) ---
    double up = win["used_percent"].AsNumber();
    if (win["used_percent"].IsNull() || up < 0.0 || up > 100.0)
        return false;

    out.usedPercent      = up;
    out.remainingPercent = 100.0 - up;
    out.remainingValue   = out.remainingPercent;
    out.totalValue       = 100.0;

    // --- limit_window_seconds (optional) → store in extra for label enrichment ---
    if (win.Has("limit_window_seconds"))
    {
        int secs = static_cast<int>(win["limit_window_seconds"].AsInt());
        if (secs > 0)
        {
            wchar_t eb[64];
            if (secs < 3600)
                swprintf(eb, 64, L"%dm window", secs / 60);
            else if (secs < 86400)
                swprintf(eb, 64, L"%dh window", secs / 3600);
            else
                swprintf(eb, 64, L"%dd window", secs / 86400);
            out.extra = eb;
            // Use this to build a better label
            out.label = out.extra;
        }
    }

    // --- reset_at (optional) ---
    if (win.Has("reset_at") && !win["reset_at"].IsNull())
    {
        if (ParseResetAt(win["reset_at"], out.resetAt))
        { /* ok */ }
        else if (!ParseISO8601(win["reset_at"].AsString(), out.resetAt))
        { /* reset_at present but unparseable — leave zero */ }
    }
    // Fallback: reset_after_seconds
    if (out.resetAt.wYear == 0 && win.Has("reset_after_seconds"))
    {
        ParseResetAfterSeconds(win["reset_after_seconds"], out.resetAt);
    }

    return true;
}

// ============================================================================
// SourceKey — non-reversible identity hash for dedup
// ============================================================================
static std::wstring OAIHash(const std::string& s)
{
    unsigned long h = 5381;
    for (char c : s) h = ((h << 5) + h) + static_cast<unsigned char>(c);
    wchar_t buf[16]; swprintf(buf, 16, L"%08lx", h);
    return buf;
}

SourceKey OpenAICodexQuotaProvider::BuildSourceKey(const ProviderQueryContext& ctx) const
{
    SourceKey k;
    k.providerType = 1;
    k.endpoint = L"https://chatgpt.com/backend-api/wham/usage";
    k.proxyMode = ctx.proxyMode;

    std::wstring path = CredentialPath();
    std::string raw;
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile != INVALID_HANDLE_VALUE)
    {
        DWORD sz = GetFileSize(hFile, nullptr); if (sz > 0 && sz < 65536) { raw.resize(sz); DWORD rd=0; ReadFile(hFile, &raw[0], sz, &rd, nullptr); raw.resize(rd); }
        CloseHandle(hFile);
        JsonValue r = JsonValue::Parse(raw);
        if (r.IsObject()) { const JsonValue& t = r["tokens"];
            if (t.IsObject()) { k.identity = OAIHash(t["account_id"].AsString()); } }
    }
    if (k.identity.empty()) k.identity = L"unknown";
    return k;
}

// ============================================================================
// Availability
// ============================================================================
bool OpenAICodexQuotaProvider::IsAvailable(const std::wstring&)
{
    std::wstring tok;
    return ReadAccessToken(tok);
}

// ============================================================================
// Query
// ============================================================================
QuotaSnapshot OpenAICodexQuotaProvider::Query(HttpHelper& http, const ProviderQueryContext& ctx)
{
    QuotaSnapshot snap;
    snap.providerType = ProviderType::OpenAI;
    snap.sourceKind   = SourceKind::SubscriptionQuota;
    snap.status       = QueryStatus::NetworkError;

    // --- Read credential (stack variable — never stored) ---
    std::wstring token;
    if (!ReadAccessToken(token))
    {
        snap.status          = QueryStatus::Unauthorized;
        snap.safeErrorCode   = 401;
        snap.safeErrorMessage = L"Codex CLI not logged in. Run `codex login` in terminal.";
        snap.displayText     = L"no-auth";
        return snap;
    }

    // --- HTTP request ---
    http.SetSecret(token);
    http.ClearExtraHeaders();
    http.AddExtraHeader(L"User-Agent: Mozilla/5.0 (Windows NT 10.0) CodexCLI/1.0");
    http.AddExtraHeader(L"Accept: application/json");
    http.SetTimeout(ctx.timeoutMs);

    std::string body = http.GetUrl(L"https://chatgpt.com/backend-api/wham/usage");
    DWORD httpStatus  = http.LastStatus();

    if (body.empty())
    {
        DWORD winErr = http.LastWinHttpError();
        snap.safeErrorCode = (httpStatus > 0) ? static_cast<int>(httpStatus)
                                             : -static_cast<int>(winErr);
        if (httpStatus == 401 || httpStatus == 403)
        {
            snap.status          = QueryStatus::Expired;
            snap.safeErrorMessage = L"Codex session expired. Run `codex login` to re-authenticate.";
        }
        else if (httpStatus == 429)
        {
            snap.status          = QueryStatus::RateLimited;
            snap.safeErrorMessage = L"OpenAI API rate-limited. Wait a few minutes.";
        }
        else
        {
            snap.status = QueryStatus::NetworkError;
            wchar_t buf[256];
            if (httpStatus > 0)
                swprintf(buf, 256, L"Network error contacting OpenAI API (HTTP %lu).", httpStatus);
            else
                swprintf(buf, 256, L"Network error contacting OpenAI API.");
            snap.safeErrorMessage = buf;
        }
        snap.displayText = StatusDisplayText(snap.status);
        return snap;
    }

    // --- Parse JSON ---
    JsonValue root = JsonValue::Parse(body);
    if (!root.IsObject())
    {
        snap.status           = QueryStatus::ProviderError;
        snap.safeErrorCode    = -1;
        snap.safeErrorMessage = L"OpenAI Codex API response format changed (not JSON object).";
        snap.displayText      = L"api-err";
        return snap;
    }

    // --- Extract windows ---
    const JsonValue& rl = root["rate_limit"];
    std::vector<QuotaMetric> parsed;

    QuotaMetric pw;
    if (ParseWindow(rl["primary_window"], L"primary", L"short", pw))
        parsed.push_back(std::move(pw));

    QuotaMetric sw;
    if (ParseWindow(rl["secondary_window"], L"secondary", L"long", sw))
        parsed.push_back(std::move(sw));

    // --- Determine status ---
    if (parsed.empty())
    {
        // HTTP 200 but no usable window data
        snap.status           = QueryStatus::ProtocolError;
        snap.safeErrorCode    = -1;
        snap.safeErrorMessage = L"OpenAI Codex API: rate_limit window data missing or invalid. Schema may have changed.";
        snap.displayText      = L"schema-err";
        return snap;
    }

    snap.status    = QueryStatus::Ready;
    GetLocalTime(&snap.fetchedAt);
    snap.metrics   = std::move(parsed);

    // --- Build displayText from primary window ---
    // Format: "12% used" or "12% used reset 14:30"
    auto& primary = snap.metrics[0];
    std::wstring rt = FormatResetTime(primary.resetAt);
    wchar_t buf[64];
    if (!rt.empty())
        swprintf(buf, 64, L"%.0f%% used %s", primary.usedPercent, rt.c_str());
    else
        swprintf(buf, 64, L"%.0f%% used", primary.usedPercent);
    snap.displayText     = buf;
    snap.displayTextPrev = buf;
    snap.everSucceeded   = true;

    return snap;
}
