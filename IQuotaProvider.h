#pragma once
#include "QuotaTypes.h"
#include "HttpHelper.h"

// ============================================================================
// IQuotaProvider — abstract interface for one data source
// ============================================================================
class IQuotaProvider
{
public:
    virtual ~IQuotaProvider() = default;

    // Check whether credentials are available on this machine (e.g. OAuth file
    // exists, API key is configured). Returns false if source is unusable.
    virtual bool IsAvailable(const std::wstring& configDir) = 0;

    // Return a stable display label for this provider (e.g. "Claude", "OpenAI")
    virtual std::wstring SourceLabel() const = 0;

    // How many metrics does this provider return for a given metricSelector?
    virtual int MetricCount() const = 0;

    // Recommended default refresh interval in minutes
    virtual int DefaultIntervalMin() const = 0;

    // Build a stable source key for deduplication. Slots with identical keys
    // share HTTP results. The identity hash must be non-reversible.
    virtual SourceKey BuildSourceKey(const ProviderQueryContext& ctx) const = 0;

    // Execute the query. The provider:
    //   - Reads credentials ONLY at call time (stack variables, never stored)
    //   - Uses a DEDICATED HttpHelper instance (the scheduler provides a fresh one)
    //   - MUST NOT block longer than context.timeoutMs
    // Returns a QuotaSnapshot with status, metrics, and pre-formatted displayText.
    virtual QuotaSnapshot Query(HttpHelper& http, const ProviderQueryContext& ctx) = 0;
};
