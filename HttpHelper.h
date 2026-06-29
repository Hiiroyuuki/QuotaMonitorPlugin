#pragma once
#include <string>
#include <windows.h>
#include <winhttp.h>

#pragma comment(lib, "winhttp.lib")

class HttpHelper
{
public:
    HttpHelper();
    ~HttpHelper();

    void SetBaseUrl(const std::wstring& host, int port);
    void SetSecret(const std::wstring& secret);
    void SetTimeout(DWORD timeoutMs);

    // Extra request headers appended to every request (e.g. API version beta).
    // Call ClearExtraHeaders() between uses to avoid leaking state.
    void AddExtraHeader(const std::wstring& headerLine);
    void ClearExtraHeaders();

    std::string Get(const std::wstring& path);
    bool Put(const std::wstring& path, const std::string& jsonBody);
    bool Patch(const std::wstring& path, const std::string& jsonBody);

    // Also supports arbitrary host + path in one call (for providers hitting
    // fixed URLs like https://api.deepseek.com/user/balance).
    std::string GetUrl(const std::wstring& url);

    std::wstring GetLastError() const { return m_lastError; }
    DWORD LastWinHttpError() const { return m_lastWinHttpError; }
    DWORD LastStatus() const { return m_lastStatus; }

private:
    HINTERNET m_hSession;
    std::wstring m_host;
    int m_port;
    std::wstring m_secret;
    DWORD m_timeout;
    std::wstring m_lastError;
    DWORD m_lastStatus = 0;
    DWORD m_lastWinHttpError = 0;
    std::wstring m_extraHeaders;   // appended verbatim to every request

    HINTERNET Connect(const std::wstring& path);
    std::string SendRequest(const std::wstring& path, const std::wstring& method,
                            const std::string* body = nullptr, const wchar_t* contentType = nullptr);
    void SetLastError(const std::wstring& msg, DWORD winHttpError = 0);
    bool ApplyProxyForUrl(HINTERNET hRequest, const std::wstring& url);
};
