#include "pch.h"
#include "HttpHelper.h"
#include <sstream>

HttpHelper::HttpHelper()
    : m_hSession(nullptr)
    , m_host(L"127.0.0.1")
    , m_port(9097)
    , m_timeout(3000)
{
    m_hSession = WinHttpOpen(L"ClashMonitorPlugin/1.0",
                              WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    if (m_hSession)
    {
        DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
        protocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
        WinHttpSetOption(m_hSession, WINHTTP_OPTION_SECURE_PROTOCOLS,
                         &protocols, sizeof(protocols));
    }
}

HttpHelper::~HttpHelper()
{
    if (m_hSession)
        WinHttpCloseHandle(m_hSession);
}

void HttpHelper::SetBaseUrl(const std::wstring& host, int port)
{
    m_host = host;
    m_port = port;
}

void HttpHelper::SetSecret(const std::wstring& secret)
{
    m_secret = secret;
}

void HttpHelper::SetTimeout(DWORD timeoutMs)
{
    m_timeout = timeoutMs;
}

void HttpHelper::SetLastError(const std::wstring& msg, DWORD winHttpError)
{
    m_lastError = msg;
    m_lastWinHttpError = winHttpError;
}

bool HttpHelper::ApplyProxyForUrl(HINTERNET hRequest, const std::wstring& url)
{
    if (!m_hSession || !hRequest) return false;

    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG ieProxy = {};
    bool applied = false;

    if (WinHttpGetIEProxyConfigForCurrentUser(&ieProxy))
    {
        if (ieProxy.lpszProxy && ieProxy.lpszProxy[0])
        {
            WINHTTP_PROXY_INFO proxyInfo = {};
            proxyInfo.dwAccessType = WINHTTP_ACCESS_TYPE_NAMED_PROXY;
            proxyInfo.lpszProxy = ieProxy.lpszProxy;
            proxyInfo.lpszProxyBypass = ieProxy.lpszProxyBypass;
            applied = WinHttpSetOption(hRequest, WINHTTP_OPTION_PROXY,
                                       &proxyInfo, sizeof(proxyInfo)) != FALSE;
        }
        else if (ieProxy.fAutoDetect || ieProxy.lpszAutoConfigUrl)
        {
            WINHTTP_AUTOPROXY_OPTIONS autoProxy = {};
            WINHTTP_PROXY_INFO proxyInfo = {};

            if (ieProxy.fAutoDetect)
            {
                autoProxy.dwFlags |= WINHTTP_AUTOPROXY_AUTO_DETECT;
                autoProxy.dwAutoDetectFlags = WINHTTP_AUTO_DETECT_TYPE_DHCP |
                                              WINHTTP_AUTO_DETECT_TYPE_DNS_A;
            }
            if (ieProxy.lpszAutoConfigUrl)
            {
                autoProxy.dwFlags |= WINHTTP_AUTOPROXY_CONFIG_URL;
                autoProxy.lpszAutoConfigUrl = ieProxy.lpszAutoConfigUrl;
            }
            autoProxy.fAutoLogonIfChallenged = TRUE;

            if (WinHttpGetProxyForUrl(m_hSession, url.c_str(), &autoProxy, &proxyInfo))
            {
                applied = WinHttpSetOption(hRequest, WINHTTP_OPTION_PROXY,
                                           &proxyInfo, sizeof(proxyInfo)) != FALSE;
                if (proxyInfo.lpszProxy) GlobalFree(proxyInfo.lpszProxy);
                if (proxyInfo.lpszProxyBypass) GlobalFree(proxyInfo.lpszProxyBypass);
            }
        }

        if (ieProxy.lpszAutoConfigUrl) GlobalFree(ieProxy.lpszAutoConfigUrl);
        if (ieProxy.lpszProxy) GlobalFree(ieProxy.lpszProxy);
        if (ieProxy.lpszProxyBypass) GlobalFree(ieProxy.lpszProxyBypass);
    }

    return applied;
}

HINTERNET HttpHelper::Connect(const std::wstring& path)
{
    if (!m_hSession) return nullptr;

    HINTERNET hConnect = WinHttpConnect(m_hSession, m_host.c_str(), m_port, 0);
    if (!hConnect) return nullptr;

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path.c_str(),
                                             nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    WinHttpCloseHandle(hConnect);

    if (hRequest)
    {
        WinHttpSetTimeouts(hRequest, m_timeout, m_timeout, m_timeout, m_timeout);
    }
    return hRequest;
}

std::string HttpHelper::SendRequest(const std::wstring& path, const std::wstring& method,
                                     const std::string* body, const wchar_t* contentType)
{
    // Reset per-request state so stale results never leak into success checks
    m_lastError.clear();
    m_lastWinHttpError = 0;
    m_lastStatus = 0;

    if (!m_hSession)
    {
        SetLastError(L"Session not initialized");
        return "";
    }

    HINTERNET hConnect = WinHttpConnect(m_hSession, m_host.c_str(), m_port, 0);
    if (!hConnect)
    {
        SetLastError(L"WinHttpConnect failed", ::GetLastError());
        return "";
    }

    LPCWSTR acceptTypes[] = { L"application/json", nullptr };
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, method.c_str(), path.c_str(),
                                             nullptr, WINHTTP_NO_REFERER,
                                             acceptTypes, 0);
    WinHttpCloseHandle(hConnect);

    if (!hRequest)
    {
        SetLastError(L"WinHttpOpenRequest failed", ::GetLastError());
        return "";
    }

    WinHttpSetTimeouts(hRequest, m_timeout, m_timeout, m_timeout, m_timeout);

    // Build headers
    std::wstring headers;
    if (body && !body->empty())
    {
        headers = L"Content-Type: application/json\r\n";
    }

    if (!m_secret.empty())
    {
        headers += L"Authorization: Bearer " + m_secret + L"\r\n";
    }

    // Extra user-supplied headers (e.g. API version beta markers)
    if (!m_extraHeaders.empty())
    {
        headers += m_extraHeaders;
        if (m_extraHeaders.back() != L'\n')
            headers += L"\r\n";
    }

    DWORD headerLen = headers.empty() ? 0 : static_cast<DWORD>(headers.length());

    BOOL result = WinHttpSendRequest(
        hRequest,
        headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
        headerLen,
        body && !body->empty() ? (LPVOID)body->data() : WINHTTP_NO_REQUEST_DATA,
        body ? (DWORD)body->size() : 0,
        body ? (DWORD)body->size() : 0,
        0);

    if (!result)
    {
        SetLastError(L"WinHttpSendRequest failed", ::GetLastError());
        WinHttpCloseHandle(hRequest);
        return "";
    }

    result = WinHttpReceiveResponse(hRequest, nullptr);
    if (!result)
    {
        SetLastError(L"WinHttpReceiveResponse failed", ::GetLastError());
        WinHttpCloseHandle(hRequest);
        return "";
    }

    // Check HTTP status
    DWORD statusCode = 0;
    DWORD statusCodeSize = sizeof(statusCode);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                         WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusCodeSize,
                         WINHTTP_NO_HEADER_INDEX);
    m_lastStatus = statusCode;

    // Check Content-Length to know expected size
    DWORD contentLength = 0;
    DWORD clSize = sizeof(contentLength);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                         WINHTTP_HEADER_NAME_BY_INDEX, &contentLength, &clSize,
                         WINHTTP_NO_HEADER_INDEX);

    std::string response;
    DWORD bytesAvailable = 0;
    // For streaming endpoints without Content-Length, read up to 1MB
    const DWORD maxRead = (contentLength > 0) ? contentLength : 1048576;
    DWORD totalRead = 0;

    while (WinHttpQueryDataAvailable(hRequest, &bytesAvailable) && bytesAvailable > 0)
    {
        DWORD toRead = bytesAvailable;
        if (totalRead + toRead > maxRead)
            toRead = maxRead - totalRead;

        std::vector<char> buffer(toRead + 1);
        DWORD bytesRead = 0;
        if (WinHttpReadData(hRequest, buffer.data(), toRead, &bytesRead))
        {
            response.append(buffer.data(), bytesRead);
            totalRead += bytesRead;
            if (totalRead >= maxRead) break;
        }
        else
        {
            SetLastError(L"WinHttpReadData failed", ::GetLastError());
            break;
        }
    }

    WinHttpCloseHandle(hRequest);

    if (statusCode >= 400)
    {
        SetLastError(L"HTTP " + std::to_wstring(statusCode) + L": "
                     + std::wstring(response.begin(), response.end()));
        return "";
    }

    return response;
}

void HttpHelper::AddExtraHeader(const std::wstring& headerLine)
{
    m_extraHeaders += headerLine;
    if (headerLine.find(L"\r\n") == std::wstring::npos)
        m_extraHeaders += L"\r\n";
}

void HttpHelper::ClearExtraHeaders()
{
    m_extraHeaders.clear();
}

std::string HttpHelper::Get(const std::wstring& path)
{
    return SendRequest(path, L"GET");
}

// GET a full URL (host + path in one). Reuses the existing session but overrides
// the host/port for this single call by reconnecting to the target host.
std::string HttpHelper::GetUrl(const std::wstring& url)
{
    m_lastError.clear();
    m_lastWinHttpError = 0;
    m_lastStatus = 0;
    if (!m_hSession) { SetLastError(L"Session not initialized"); return ""; }

    // Parse scheme://host[:port]/path
    std::wstring host; int port = 443; std::wstring path = L"/";
    size_t ps = url.find(L"://");
    size_t hostStart = (ps != std::wstring::npos) ? ps + 3 : 0;
    size_t slash = url.find(L'/', hostStart);
    if (slash != std::wstring::npos) { path = url.substr(slash); }
    std::wstring hostPart = url.substr(hostStart, slash - hostStart);
    size_t col = hostPart.find(L':');
    if (col != std::wstring::npos) { host = hostPart.substr(0, col); port = _wtoi(hostPart.substr(col+1).c_str()); }
    else { host = hostPart; }

    bool isHttps = (url.find(L"https://") == 0 || url.find(L"HTTPS://") == 0);
    DWORD flags = isHttps ? WINHTTP_FLAG_SECURE : 0;

    HINTERNET hConnect = WinHttpConnect(m_hSession, host.c_str(), port, 0);
    if (!hConnect) { SetLastError(L"WinHttpConnect(GETURL) failed", ::GetLastError()); return ""; }

    LPCWSTR acceptTypes[] = { L"application/json", nullptr };
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path.c_str(),
        nullptr, WINHTTP_NO_REFERER, acceptTypes, flags);
    WinHttpCloseHandle(hConnect);
    if (!hRequest) { SetLastError(L"WinHttpOpenRequest(GETURL) failed", ::GetLastError()); return ""; }

    WinHttpSetTimeouts(hRequest, m_timeout, m_timeout, m_timeout, m_timeout);
    ApplyProxyForUrl(hRequest, url);

    std::wstring headers;
    if (!m_secret.empty()) { headers += L"Authorization: Bearer " + m_secret + L"\r\n"; }
    if (!m_extraHeaders.empty()) { headers += m_extraHeaders; }
    DWORD hdrLen = headers.empty() ? 0 : static_cast<DWORD>(headers.length());

    if (!WinHttpSendRequest(hRequest, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
        hdrLen, WINHTTP_NO_REQUEST_DATA, 0, 0, 0))
    {
        SetLastError(L"WinHttpSendRequest(GETURL) failed", ::GetLastError());
        WinHttpCloseHandle(hRequest);
        return "";
    }
    if (!WinHttpReceiveResponse(hRequest, nullptr))
    {
        SetLastError(L"WinHttpReceiveResponse(GETURL) failed", ::GetLastError());
        WinHttpCloseHandle(hRequest);
        return "";
    }

    DWORD statusCode = 0, scSize = sizeof(statusCode);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &scSize, WINHTTP_NO_HEADER_INDEX);
    m_lastStatus = statusCode;

    std::string response; DWORD avail = 0, total = 0;
    while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0)
    {
        std::vector<char> buf(avail + 1); DWORD rd = 0;
        if (WinHttpReadData(hRequest, buf.data(), avail, &rd))
        { response.append(buf.data(), rd); total += rd; }
        else { SetLastError(L"WinHttpReadData(GETURL) failed", ::GetLastError()); break; }
    }
    WinHttpCloseHandle(hRequest);

    if (statusCode >= 400) { SetLastError(L"HTTP " + std::to_wstring(statusCode)); return ""; }
    return response;
}

bool HttpHelper::Put(const std::wstring& path, const std::string& jsonBody)
{
    // Clash returns 204 No Content (empty body) on success — judge by HTTP status only
    SendRequest(path, L"PUT", &jsonBody);
    return m_lastStatus >= 200 && m_lastStatus < 300;
}

bool HttpHelper::Patch(const std::wstring& path, const std::string& jsonBody)
{
    SendRequest(path, L"PATCH", &jsonBody);
    return m_lastStatus >= 200 && m_lastStatus < 300;
}
