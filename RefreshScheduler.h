#pragma once
#include "QuotaTypes.h"
#include "IQuotaProvider.h"
#include "HttpHelper.h"
#include <unordered_map>
#include <vector>
#include <memory>

// ============================================================================
// RefreshScheduler — background task dispatcher.
//
// - Tick() checks each enabled slot; if refresh interval has elapsed, spawns a
//   detached worker thread that calls the provider's Query().
// - Per-SourceKey in-flight locks prevent concurrent requests to the same
//   identity (different DeepSeek keys or OAuth accounts run independently).
// - Slots with identical SourceKeys share one HTTP result.
// - Exponential backoff on consecutive failures.
// - refreshIntervalMinutes == 0 means manual-only.
// ============================================================================

class RefreshScheduler
{
public:
    RefreshScheduler();
    ~RefreshScheduler();

    void Tick(const MonitorSlotConfig configs[8],
              IQuotaProvider* providers[PROVIDER_COUNT],
              const std::wstring& configDir);

    void ForceRefresh(int slotIndex);
    QuotaSnapshot GetSnapshot(int slotIndex) const;
    void Shutdown();

    // --- Diagnostic log ---
    // Returns the last N diagnostic entries (cleared after read).
    std::vector<DiagEntry> DrainDiagLog();
    static constexpr int MAX_DIAG = 64;

private:
    struct SlotState {
        QuotaSnapshot snapshot;
        DWORD         lastAttemptTick = 0;   // GetTickCount of last dispatch
        int           consecutiveFailures = 0;
    };

    // Per-sourceKey state
    struct SourceState {
        std::atomic<bool> inflight{false};
        int               consecutiveFailures = 0;
        DWORD             lastSuccessTick = 0;
    };

    mutable std::mutex m_mutex;
    SlotState m_slots[8];

    // sourceKey → state (for inflight + backoff tracking)
    mutable std::mutex m_srcMutex;
    std::unordered_map<SourceKey, SourceState, SourceKeyHash> m_sourceStates;

    std::atomic<bool> m_forceRefresh[8] = {};
    std::atomic<bool> m_quit{false};

    // Diagnostic ring buffer
    mutable std::mutex m_diagMutex;
    DiagEntry m_diagRing[MAX_DIAG];
    int       m_diagWrite = 0;
    int       m_diagCount = 0;
    void PushDiag(const DiagEntry& e);

    // Exponential backoff: 1→2→4→8→16→30 (max 30 min)
    static int BackoffMinutes(int consecutiveFailures);
};
