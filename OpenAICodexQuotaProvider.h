#pragma once
#include "IQuotaProvider.h"
#include "JsonParser.h"

class OpenAICodexQuotaProvider : public IQuotaProvider
{
public:
    bool        IsAvailable(const std::wstring& configDir) override;
    std::wstring SourceLabel() const override { return L"OpenAI"; }
    int         MetricCount() const override { return 2; }
    int         DefaultIntervalMin() const override { return 15; }
    SourceKey   BuildSourceKey(const ProviderQueryContext& ctx) const override;

    QuotaSnapshot Query(HttpHelper& http, const ProviderQueryContext& ctx) override;

private:
    static std::wstring CredentialPath();
    static bool ReadAccessToken(std::wstring& outToken);
    // Returns true if the window JSON contained a valid used_percent.
    // Fills 'out' with the parsed metric on success.
    static bool ParseWindow(const JsonValue& window, const wchar_t* key,
                            const wchar_t* label, QuotaMetric& out);
};
