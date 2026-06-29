#pragma once
#include "IQuotaProvider.h"
#include "JsonParser.h"

class ClaudeQuotaProvider : public IQuotaProvider
{
public:
    bool        IsAvailable(const std::wstring& configDir) override;
    std::wstring SourceLabel() const override { return L"Claude"; }
    int         MetricCount() const override { return 2; }
    int         DefaultIntervalMin() const override { return 15; }
    SourceKey   BuildSourceKey(const ProviderQueryContext& ctx) const override;

    QuotaSnapshot Query(HttpHelper& http, const ProviderQueryContext& ctx) override;

private:
    static std::wstring CredentialPath();
    static bool ReadAccessToken(std::wstring& outToken);
    static std::wstring FormatResetTime(const SYSTEMTIME& st);
    static QuotaMetric ParseWindow(const JsonValue& window, const wchar_t* key, const wchar_t* label);
};
