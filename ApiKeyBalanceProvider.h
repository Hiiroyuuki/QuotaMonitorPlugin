#pragma once
#include "IQuotaProvider.h"
#include "SecureConfigStore.h"

class ApiKeyBalanceProvider : public IQuotaProvider
{
public:
    ApiKeyBalanceProvider(ProviderType type, SecureConfigStore& secureStore);

    bool IsAvailable(const std::wstring& configDir) override;
    std::wstring SourceLabel() const override;
    int MetricCount() const override { return 1; }
    int DefaultIntervalMin() const override { return 30; }
    SourceKey BuildSourceKey(const ProviderQueryContext& ctx) const override;
    QuotaSnapshot Query(HttpHelper& http, const ProviderQueryContext& ctx) override;

private:
    ProviderType m_type;
    SecureConfigStore& m_secureStore;

    QuotaSnapshot QueryKimi(HttpHelper& http, const ProviderQueryContext& ctx, const std::wstring& apiKey);
    QuotaSnapshot QueryNoPublicBalance(const ProviderQueryContext& ctx);
};
