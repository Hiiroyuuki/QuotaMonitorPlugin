#pragma once
#include "IQuotaProvider.h"

// Forward declare
class SecureConfigStore;

class DeepSeekBalanceProvider : public IQuotaProvider
{
public:
    explicit DeepSeekBalanceProvider(SecureConfigStore& secureStore);

    bool        IsAvailable(const std::wstring& configDir) override;
    std::wstring SourceLabel() const override { return L"DeepSeek"; }
    int         MetricCount() const override { return 0; }
    int         DefaultIntervalMin() const override { return 0; }
    SourceKey   BuildSourceKey(const ProviderQueryContext& ctx) const override;

    QuotaSnapshot Query(HttpHelper& http, const ProviderQueryContext& ctx) override;

private:
    SecureConfigStore& m_secureStore;
};
