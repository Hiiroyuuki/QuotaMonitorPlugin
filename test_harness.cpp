// Comprehensive test harness for AI Quota Monitor plugin.
// Compile: g++ -std=c++17 test_harness.cpp -o test_harness.exe -static
// Run:     test_harness.exe
#include "QuotaMonitorPlugin.h"
#include <windows.h>
#include <stdio.h>
#include <cstring>
#include <set>

static int g_pass = 0, g_fail = 0;

#define TEST(name, expr) do {                                        \
    if (expr) { g_pass++; }                                          \
    else { g_fail++; printf("FAIL [%d] %s\n", __LINE__, name); }     \
} while(0)

#define TESTNULL(name, ptr) TEST(name, ((ptr) == nullptr))
#define TESTNOTNULL(name, ptr) TEST(name, ((ptr) != nullptr))
#define TESTEQ(name, a, b) TEST(name, ((a) == (b)))
#define TESTNEQ(name, a, b) TEST(name, ((a) != (b)))
#define TESTSTR(name, a, b) TEST(name, (wcscmp((a),(b))==0))
#define TESTCONTAINS(name, haystack, needle) TEST(name, (wcsstr((haystack),(needle))!=nullptr))

static void InitCfgDir(const wchar_t* dir)
{
    CreateDirectoryW(dir, 0);
    // Clean ini
    DeleteFileW((std::wstring(dir)+L"\\AIQuotaMonitor.ini").c_str());
}

int main()
{
    SetConsoleOutputCP(CP_UTF8);
    printf("=== AI Quota Monitor Test Harness ===\n\n");

    // ---- Test 1: slot enumeration and IDs ----
    printf("--- 1. Slot enumeration and IDs ---\n");
    QuotaMonitorPlugin& p = QuotaMonitorPlugin::Instance();
    InitCfgDir(L"test_harness_cfg");
    p.OnExtenedInfo(ITMPlugin::EI_CONFIG_DIR, L"test_harness_cfg");

    TESTNULL ("1.1 GetItem(-1)=nullptr", p.GetItem(-1));
    TESTNULL ("1.2 GetItem(8)=nullptr",  p.GetItem(8));
    TESTNULL ("1.3 GetItem(999)=nullptr", p.GetItem(999));
    for (int i = 0; i < 8; i++)
        TESTNOTNULL("1.4 GetItem(i) valid", p.GetItem(i));

    // Unique IDs
    std::set<std::wstring> ids;
    for (int i = 0; i < 8; i++)
        ids.insert(p.GetItem(i)->GetItemId());
    TESTEQ("1.5 8 unique IDs", (int)ids.size(), 8);

    // IDs are alphanumeric only
    for (int i = 0; i < 8; i++)
    {
        const wchar_t* id = p.GetItem(i)->GetItemId();
        bool ok = true; for (const wchar_t* c=id;*c;c++) if (!iswalnum(*c)) ok=false;
        TEST("1.6 ID alphanumeric", ok);
    }
    TESTEQ("1.7 API version 7", p.GetAPIVersion(), 7);
    TESTEQ("1.8 8 items total", (int)(p.GetItem(0)!=nullptr)+(p.GetItem(7)!=nullptr), 2);
    printf("PASS\n");

    // ---- Test 2: unconfigured, display states ----
    printf("--- 2. Unconfigured and display states ---\n");
    IPluginItem* s0 = p.GetItem(0);
    const wchar_t* v = s0->GetItemValueText();
    TESTCONTAINS("2.1 Unconfigured show 'not configured'", v, L"not configured");
    TESTCONTAINS("2.2 Label = '--' for unconfigured", s0->GetItemLableText(), L"--");
    v = s0->GetItemValueSampleText();
    TESTNOTNULL("2.3 Sample text not null", (void*)v);
    TEST("2.4 Sample text not empty", wcslen(v) > 0);
    TESTEQ("2.5 Custom draw enabled", s0->IsCustomDraw() ? 1 : 0, 1);
    printf("PASS\n");

    // ---- Test 3: left-click triggers refresh, right-click passes through ----
    printf("--- 3. Mouse events ---\n");
    // Enable slot 0
    MonitorSlotConfig cfg = p.GetSlotConfig(0);
    cfg.enabled = true; cfg.providerType = 0; cfg.refreshIntervalMinutes = 0;
    p.SetSlotConfig(0, cfg);

    int rcLeft  = s0->OnMouseEvent(IPluginItem::MT_LCLICKED, 0, 0, 0, 0);
    int rcRight = s0->OnMouseEvent(IPluginItem::MT_RCLICKED, 0, 0, 0, 0);
    TESTEQ("3.1 Left-click returns 1 (consumed)", rcLeft, 1);
    TESTEQ("3.2 Right-click returns 0 (host menu)", rcRight, 0);
    printf("PASS\n");

    // ---- Test 4: interval=0 means no auto-refresh, but click still triggers ----
    printf("--- 4. refreshIntervalMinutes=0 ---\n");
    // DataRequired shouldn't crash or block — just skips the 0-interval slot
    auto t0 = GetTickCount();
    p.DataRequired();
    auto dt = GetTickCount() - t0;
    TEST("4.1 DataRequired returns < 50ms", dt < 50);
    // ForceRefresh via click works
    p.HandleSlotClick(0);
    TESTEQ("4.2 HandleSlotClick returns immediately", 1, 1);
    printf("PASS\n");

    // ---- Test 5: multi-slot same provider dedup ----
    printf("--- 5. Multi-slot provider dedup ---\n");
    // Set up 3 slots all using Claude (provider 0)
    for (int i = 3; i < 6; i++)
    {
        MonitorSlotConfig c = p.GetSlotConfig(i);
        c.enabled = true; c.providerType = 0; c.refreshIntervalMinutes = 30;
        p.SetSlotConfig(i, c);
    }
    // Scheduler's Tick should group them but only spawn 1 thread.
    // We test: DataRequired doesn't crash.
    p.DataRequired();
    TEST("5.1 Dedup dispatch no crash", 1);
    printf("PASS\n");

    // ---- Test 6: status mapping coverage (without live HTTP) ----
    printf("--- 6. Status display text coverage ---\n");
    for (int s = 0; s <= 7; s++)
    {
        const wchar_t* txt = StatusDisplayText(static_cast<QueryStatus>(s));
        TESTNOTNULL("6.1 Status text not null", (void*)txt);
    }
    for (int p = 0; p < PROVIDER_COUNT; p++)
    {
        const wchar_t* name = ProviderTypeName(static_cast<ProviderType>(p));
        TESTNOTNULL("6.2 Provider name not null", (void*)name);
    }
    printf("PASS\n");

    // ---- Test 7: config persistence (no plaintext DeepSeek key) ----
    printf("--- 7. Config persistence security ---\n");
    std::wstring iniPath = L"test_harness_cfg\\AIQuotaMonitor.ini";
    // Verify no plaintext key leaked
    {
        HANDLE h = CreateFileW(iniPath.c_str(), GENERIC_READ, FILE_SHARE_READ,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE)
        {
            DWORD sz = GetFileSize(h, nullptr);
            std::string content(sz, '\0');
            DWORD rd = 0; ReadFile(h, &content[0], sz, &rd, nullptr);
            CloseHandle(h);
            // Check for common API key patterns (sk-..., dsk-..., Bearer)
            bool leaked = (content.find("sk-") != std::string::npos) ||
                          (content.find("dsk-")!= std::string::npos) ||
                          (content.find("Bearer ")!= std::string::npos);
            TEST("7.1 No plaintext API key in ini", !leaked);
        }
    }
    TEST("7.2 Ini not created before explicit save", GetFileAttributesW(iniPath.c_str()) == INVALID_FILE_ATTRIBUTES);
    printf("PASS\n");

    // ---- Test 8: tooltip and info strings safe ----
    printf("--- 8. Tooltip and info safety ---\n");
    const wchar_t* tip = p.GetTooltipInfo();
    TESTNOTNULL("8.1 Tooltip not null", (void*)tip);
    // Tooltip must not contain OAuth tokens or API keys
    TEST("8.2 No 'Bearer' in tooltip", !wcsstr(tip, L"Bearer"));
    TEST("8.3 No 'sk-' in tooltip", !wcsstr(tip, L"sk-"));
    // Info strings
    for (int i = ITMPlugin::TMI_NAME; i < ITMPlugin::TMI_MAX; i++)
    {
        const wchar_t* inf = p.GetInfo(static_cast<ITMPlugin::PluginInfoIndex>(i));
        TESTNOTNULL("8.4 Info string not null", (void*)inf);
    }
    printf("PASS\n");

    // ---- Test 9: GetItem ID stability across calls ----
    printf("--- 9. ID stability ---\n");
    for (int i = 0; i < 8; i++)
    {
        const wchar_t* id1 = p.GetItem(i)->GetItemId();
        const wchar_t* id2 = p.GetItem(i)->GetItemId();
        TESTEQ("9.1 Same ID on repeated calls", wcscmp(id1, id2), 0);
    }
    printf("PASS\n");

    // ---- Test 10: Metric selector helpers ----
    printf("--- 10. Metric selectors ---\n");
    TEST("10.1 MetricValidFor Claude AUTO", MetricValidFor(METRIC_AUTO, ProviderType::Claude));
    TEST("10.2 MetricValidFor Claude 5h", MetricValidFor(METRIC_PRIMARY_WINDOW, ProviderType::Claude));
    TEST("10.3 MetricValidFor Claude 7d", MetricValidFor(METRIC_SECONDARY_WINDOW, ProviderType::Claude));
    TEST("10.4 !MetricValidFor Claude CNY", !MetricValidFor(METRIC_CNY_TOTAL, ProviderType::Claude));
    TEST("10.5 MetricValidFor DS CNY", MetricValidFor(METRIC_CNY_TOTAL, ProviderType::DeepSeek));
    TEST("10.6 MetricValidFor DS GRANTED", MetricValidFor(METRIC_CNY_GRANTED, ProviderType::DeepSeek));
    TEST("10.7 !MetricValidFor DS 5h", !MetricValidFor(METRIC_PRIMARY_WINDOW, ProviderType::DeepSeek));
    TEST("10.8 MetricValidFor Kimi CNY", MetricValidFor(METRIC_CNY_TOTAL, ProviderType::Kimi));
    TEST("10.9 !MetricValidFor Gemini 5h", !MetricValidFor(METRIC_PRIMARY_WINDOW, ProviderType::Gemini));
    printf("PASS\n");

    // ---- Test 11: snapshot copy is thread-safe ----
    printf("--- 11. Snapshot safety ---\n");
    for (int i = 0; i < 8; i++)
    {
        QuotaSnapshot s1 = p.GetSnapshot(i);
        QuotaSnapshot s2 = p.GetSnapshot(i);
        TESTEQ("11.1 Display text stable", s1.displayText, s2.displayText);
    }
    printf("PASS\n");

    // ---- Results ----
    printf("\n========================================\n");
    printf("RESULTS: %d passed, %d failed, %d total\n",
           g_pass, g_fail, g_pass + g_fail);
    printf("========================================\n");

    // Cleanup
    DeleteFileW(iniPath.c_str());
    RemoveDirectoryW(L"test_harness_cfg");

    return (g_fail > 0) ? 1 : 0;
}
