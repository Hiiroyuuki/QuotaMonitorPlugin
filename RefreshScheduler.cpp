#include "pch.h"
#include "RefreshScheduler.h"
#include <algorithm>

RefreshScheduler::RefreshScheduler()
{
    for (int i = 0; i < 8; i++)
        m_slots[i].snapshot.displayText = L"--";
}

RefreshScheduler::~RefreshScheduler() { Shutdown(); }

// Exponential backoff in minutes: 1,2,4,8,16,30 (cap)
int RefreshScheduler::BackoffMinutes(int cf) {
    if (cf <= 1) return 0;    // first failure: no backoff
    int m = 1 << std::min(cf - 1, 4); // 2^1..2^4 = 2,4,8,16
    return std::min(m, 30);
}

void RefreshScheduler::PushDiag(const DiagEntry& e)
{
    std::lock_guard<std::mutex> lock(m_diagMutex);
    m_diagRing[m_diagWrite] = e;
    m_diagWrite = (m_diagWrite + 1) % MAX_DIAG;
    if (m_diagCount < MAX_DIAG) m_diagCount++;
}

std::vector<DiagEntry> RefreshScheduler::DrainDiagLog()
{
    std::lock_guard<std::mutex> lock(m_diagMutex);
    std::vector<DiagEntry> out;
    out.reserve(m_diagCount);
    for (int i = 0; i < m_diagCount; i++)
        out.push_back(m_diagRing[(m_diagWrite - m_diagCount + i + MAX_DIAG) % MAX_DIAG]);
    m_diagCount = 0;
    return out;
}

// ============================================================================
// Tick
// ============================================================================
void RefreshScheduler::Tick(const MonitorSlotConfig configs[8],
                             IQuotaProvider* providers[PROVIDER_COUNT],
                             const std::wstring& configDir)
{
    if (m_quit.load()) return;
    DWORD now = GetTickCount();

    // --- Gather eligible slots grouped by SourceKey ---
    struct Plan { int slot; SourceKey key; int intervalMin; bool force; };
    std::vector<Plan> eligible;

    for (int i = 0; i < 8; i++)
    {
        const auto& cfg = configs[i];
        if (!cfg.enabled) continue;
        int pi = cfg.providerType;
        if (pi < 0 || pi >= PROVIDER_COUNT || !providers[pi]) continue;

        // Build source key for this slot
        ProviderQueryContext pctx;
        pctx.configDir  = configDir;
        pctx.slotIndex  = i;
        pctx.proxyMode  = cfg.proxyMode;
        SourceKey sk = providers[pi]->BuildSourceKey(pctx);

        // Check backoff
        int backoffMin = 0;
        {
            std::lock_guard<std::mutex> lk(m_srcMutex);
            auto it = m_sourceStates.find(sk);
            if (it != m_sourceStates.end())
                backoffMin = BackoffMinutes(it->second.consecutiveFailures);
        }

        bool force = m_forceRefresh[i].exchange(false);
        bool due  = false;
        if (!force && cfg.refreshIntervalMinutes > 0)
        {
            DWORD effectiveMin = static_cast<DWORD>(std::max(cfg.refreshIntervalMinutes, backoffMin));
            due = ((now - m_slots[i].lastAttemptTick) / 60000UL >= effectiveMin);
        }

        if (force || due)
            eligible.push_back({ i, sk, cfg.refreshIntervalMinutes, force });
    }

    if (eligible.empty()) return;

    // --- Dedup + dispatch: one thread per unique SourceKey ---
    struct Disp { SourceKey key; std::vector<int> slots; int providerIdx; };
    std::vector<Disp> dispatches;

    for (auto& e : eligible)
    {
        // Find existing dispatch group for this key
        bool found = false;
        for (auto& d : dispatches)
        {
            if (d.key == e.key) { d.slots.push_back(e.slot); found = true; break; }
        }
        if (found) continue;

        // Check inflight
        {
            std::lock_guard<std::mutex> lk(m_srcMutex);
            auto& st = m_sourceStates[e.key];
            if (st.inflight.load())
            {
                if (e.force)
                    m_forceRefresh[e.slot].store(true);
                continue;
            }
            st.inflight.store(true);
        }

        Disp d; d.key = e.key; d.slots.push_back(e.slot);
        d.providerIdx = e.key.providerType;
        dispatches.push_back(std::move(d));
    }

    for (auto& d : dispatches)
    {
        SourceKey key = d.key;
        std::vector<int> slotSet = d.slots;
        int provIdx = d.providerIdx;
        IQuotaProvider* prov = providers[provIdx];
        std::wstring dir = configDir;
        DWORD tickNow = now;

        std::thread([this, key, prov, dir, slotSet, tickNow, provIdx]()
        {
            HttpHelper http;
            http.SetTimeout(8000);

            DiagEntry diag;
            diag.slotIndex    = slotSet.empty() ? 0 : slotSet[0];
            diag.providerType = provIdx;
            diag.triggerType  = 0; // scheduled
            diag.proxyMode    = key.proxyMode;
            diag.sourceKeyHash= key.identity;
            diag.startTick    = GetTickCount();
            diag.winHttpStage = L"connect";

            ProviderQueryContext ctx;
            ctx.configDir  = dir;
            ctx.timeoutMs  = 8000;
            ctx.slotIndex  = diag.slotIndex;
            ctx.proxyMode  = key.proxyMode;
            ctx.diag       = &diag;

            QuotaSnapshot result = prov->Query(http, ctx);

            diag.httpStatus    = http.LastStatus();
            diag.winHttpError  = http.LastWinHttpError();
            diag.endTick       = GetTickCount();
            diag.resultStatus  = static_cast<int>(result.status);
            diag.safeErrorCode = result.safeErrorCode;

            PushDiag(diag);

            // Update snapshots
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                for (int si : slotSet)
                {
                    QuotaSnapshot& old = m_slots[si].snapshot;
                    m_slots[si].lastAttemptTick = diag.startTick;

                    if (result.status == QueryStatus::Ready)
                    {
                        result.displayTextPrev = result.displayText;
                        result.everSucceeded = true;
                        old = result;
                    }
                    else if (old.everSucceeded)
                    {
                        old.status           = QueryStatus::Stale;
                        old.safeErrorCode    = result.safeErrorCode;
                        old.safeErrorMessage = result.safeErrorMessage;
                    }
                    else
                    {
                        old = result;
                    }
                }
            }

            // Update source state (backoff counters)
            {
                std::lock_guard<std::mutex> lk(m_srcMutex);
                auto& st = m_sourceStates[key];
                if (result.status == QueryStatus::Ready)
                {
                    st.consecutiveFailures = 0;
                    st.lastSuccessTick = diag.endTick;
                }
                else
                {
                    st.consecutiveFailures++;
                }
                st.inflight.store(false);
            }
        }).detach();
    }
}

// ============================================================================
// ForceRefresh
// ============================================================================
void RefreshScheduler::ForceRefresh(int slotIndex)
{
    if (slotIndex >= 0 && slotIndex < 8)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            QuotaSnapshot& snap = m_slots[slotIndex].snapshot;
            if (snap.everSucceeded && snap.displayTextPrev.empty())
                snap.displayTextPrev = snap.displayText;
            snap.status = QueryStatus::Loading;
            snap.displayText = L"refreshing";
            snap.safeErrorCode = 0;
            snap.safeErrorMessage.clear();
        }
        m_forceRefresh[slotIndex].store(true);
    }
}

// ============================================================================
// GetSnapshot
// ============================================================================
QuotaSnapshot RefreshScheduler::GetSnapshot(int slotIndex) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (slotIndex >= 0 && slotIndex < 8)
        return m_slots[slotIndex].snapshot;
    QuotaSnapshot e; e.displayText = L"--"; return e;
}

void RefreshScheduler::Shutdown()
{
    m_quit.store(true);
}
