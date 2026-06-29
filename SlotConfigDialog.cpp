#include "pch.h"
#include "SlotConfigDialog.h"
#include "ProviderIcons.h"
#include <algorithm>
#include <CommCtrl.h>
#pragma comment(lib, "comctl32.lib")

enum {
    CID_LIST = 300,
    CID_ENABLE,
    CID_NAME,
    CID_PROVIDER,
    CID_METRIC,
    CID_INTERVAL,
    CID_REFRESH,
    CID_STATUS,
    CID_KEY,
    CID_CLEAR,
    CID_PLAN_WARN,
    CID_PLAN_CRIT,
    CID_BAL_WARN,
    CID_BAL_CRIT,
    CID_OKBTN = 400,
    CID_CANCELBTN
};

struct DlgCtx {
    SlotConfigCallbacks cb;
    int  cur = 0;
    bool dirty = false;
    bool done = false;

    HWND hList = nullptr;
    HWND hEn = nullptr;
    HWND hName = nullptr;
    HWND hProv = nullptr;
    HWND hMet = nullptr;
    HWND hInt = nullptr;
    HWND hRefresh = nullptr;
    HWND hStatus = nullptr;
    HWND hKey = nullptr;
    HWND hClear = nullptr;
    HWND hKeyLabel = nullptr;
    HWND hPlanWarn = nullptr;
    HWND hPlanCrit = nullptr;
    HWND hBalWarn = nullptr;
    HWND hBalCrit = nullptr;

    HFONT hTitleFont = nullptr;
    HFONT hHeaderFont = nullptr;
    HFONT hTextFont = nullptr;
    HFONT hSmallFont = nullptr;
    HBRUSH hBgBrush = nullptr;
    HBRUSH hPanelBrush = nullptr;
};

static const int INTERVALS[] = { 0, 1, 5, 15, 30, 60, 120, 360, 720, 1440, -1 };
static const wchar_t* INTERVAL_NAMES[] = {
    L"Manual only", L"1 min", L"5 min", L"15 min", L"30 min",
    L"1 hour", L"2 hours", L"6 hours", L"12 hours", L"24 hours", nullptr
};

static const COLORREF COL_BG       = RGB(246, 248, 251);
static const COLORREF COL_PANEL    = RGB(252, 254, 255);
static const COLORREF COL_BORDER   = RGB(222, 228, 237);
static const COLORREF COL_TEXT     = RGB(28, 34, 42);
static const COLORREF COL_MUTED    = RGB(101, 113, 128);
static const COLORREF COL_SELECTED = RGB(232, 241, 255);

static HFONT MakeFont(int pt, int weight)
{
    HDC dc = GetDC(nullptr);
    int h = -MulDiv(pt, GetDeviceCaps(dc, LOGPIXELSY), 72);
    ReleaseDC(nullptr, dc);
    return CreateFontW(h, 0, 0, 0, weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

static COLORREF ProviderAccent(ProviderType pt)
{
    switch (pt)
    {
    case ProviderType::Claude:   return RGB(216, 124, 57);
    case ProviderType::OpenAI:   return RGB(32, 164, 121);
    case ProviderType::DeepSeek: return RGB(45, 132, 214);
    case ProviderType::MiniMax:  return RGB(230, 44, 92);
    case ProviderType::GLM:      return RGB(66, 72, 82);
    case ProviderType::MiMo:     return RGB(77, 93, 117);
    case ProviderType::Gemini:   return RGB(117, 91, 226);
    case ProviderType::Kimi:     return RGB(22, 95, 230);
    default:                     return RGB(116, 128, 142);
    }
}

static const wchar_t* ProviderDisplayName(int providerType)
{
    switch (providerType)
    {
    case 0: return L"Claude Code";
    case 1: return L"OpenAI Codex";
    case 2: return L"DeepSeek";
    case 3: return L"MiniMax";
    case 4: return L"GLM";
    case 5: return L"MiMo";
    case 6: return L"Gemini";
    case 7: return L"Kimi";
    default: return L"Unknown";
    }
}

static double RemainingPercent(const QuotaMetric& metric)
{
    if (metric.remainingPercent > 0.0 || metric.usedPercent >= 100.0)
        return std::max(0.0, std::min(100.0, metric.remainingPercent));
    return std::max(0.0, std::min(100.0, 100.0 - metric.usedPercent));
}

static std::wstring PercentText(double value)
{
    wchar_t buf[24];
    swprintf(buf, 24, L"%.0f%%", std::max(0.0, std::min(100.0, value)));
    return buf;
}

static std::wstring PlanSummary(const QuotaSnapshot& snap)
{
    if (snap.metrics.empty())
        return snap.displayText.empty() ? L"No quota data yet." : snap.displayText;

    std::wstring s = L"5h: " + PercentText(RemainingPercent(snap.metrics[0])) + L" left";
    if (snap.metrics.size() > 1)
        s += L", 7d: " + PercentText(RemainingPercent(snap.metrics[1])) + L" left";
    return s;
}

static std::wstring StatusSummary(const MonitorSlotConfig& cfg, const QuotaSnapshot& snap)
{
    if (!cfg.enabled)
        return L"Disabled. Enable this slot to show it in the TrafficMonitor taskbar.";
    if (snap.status == QueryStatus::Loading)
        return snap.everSucceeded ? L"Refreshing. The taskbar is showing an update state."
                                  : L"Refreshing. Waiting for the first provider response.";
    if (snap.status == QueryStatus::Ready)
    {
        if (snap.sourceKind == SourceKind::SubscriptionQuota)
            return L"Ready. " + PlanSummary(snap);
        return L"Ready. " + (snap.displayText.empty() ? L"Balance data is available." : snap.displayText);
    }
    if (snap.status == QueryStatus::Stale && snap.everSucceeded)
        return L"Stale. Showing the last successful value until the next refresh works.";

    std::wstring msg = StatusDisplayText(snap.status);
    if (!snap.safeErrorMessage.empty())
        msg += L". " + snap.safeErrorMessage;
    return msg;
}

static void DrawTextLine(HDC dc, const std::wstring& text, RECT rc, HFONT font,
                         COLORREF color, UINT flags)
{
    HFONT oldFont = (HFONT)SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), -1, &rc, flags | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, oldFont);
}

static void FillRoundRect(HDC dc, RECT rc, COLORREF fill, COLORREF border, int radius)
{
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HBRUSH oldBrush = (HBRUSH)SelectObject(dc, brush);
    HPEN oldPen = (HPEN)SelectObject(dc, pen);
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

static void DrawProviderBadge(HDC dc, RECT rc, ProviderType pt, HFONT font)
{
    (void)font;
    ProviderIcons::Draw(dc, pt, rc, false);
}

static HWND MakeLabel(HWND parent, HINSTANCE hi, const wchar_t* text,
                      int x, int y, int w, int h, HFONT font)
{
    HWND hwnd = CreateWindowExW(WS_EX_TRANSPARENT, L"STATIC", text,
        WS_CHILD | WS_VISIBLE, x, y, w, h, parent, nullptr, hi, nullptr);
    SendMessageW(hwnd, WM_SETFONT, (WPARAM)font, TRUE);
    return hwnd;
}

static void SetFont(HWND hwnd, HFONT font)
{
    SendMessageW(hwnd, WM_SETFONT, (WPARAM)font, TRUE);
}

static void SetDoubleText(HWND hwnd, double value)
{
    wchar_t buf[32];
    swprintf(buf, 32, L"%.0f", value);
    SetWindowTextW(hwnd, buf);
}

static double GetDoubleText(HWND hwnd, double fallback)
{
    wchar_t buf[32] = {};
    GetWindowTextW(hwnd, buf, 32);
    if (buf[0] == L'\0') return fallback;
    return _wtof(buf);
}

static void LoadThresholdDefaults(DlgCtx* c, ProviderType pt)
{
    SetDoubleText(c->hPlanWarn, DefaultPlanWarnPercent(pt));
    SetDoubleText(c->hPlanCrit, DefaultPlanCriticalPercent(pt));
    SetDoubleText(c->hBalWarn, DefaultBalanceWarnValue(pt));
    SetDoubleText(c->hBalCrit, DefaultBalanceCriticalValue(pt));
}

static void PopMetric(DlgCtx* c, ProviderType pt, int curSel)
{
    SendMessageW(c->hMet, CB_RESETCONTENT, 0, 0);

    if (!ProviderUsesPlanQuota(pt))
    {
        SendMessageW(c->hMet, CB_ADDSTRING, 0, (LPARAM)MetricSelectorName(METRIC_AUTO));
        SendMessageW(c->hMet, CB_SETITEMDATA, 0, METRIC_AUTO);
        for (int m = METRIC_CNY_TOTAL; m <= METRIC_CNY_TOPPED; m++)
        {
            int idx = (int)SendMessageW(c->hMet, CB_ADDSTRING, 0, (LPARAM)MetricSelectorName(m));
            SendMessageW(c->hMet, CB_SETITEMDATA, idx, m);
        }
    }
    else
    {
        int idx1 = (int)SendMessageW(c->hMet, CB_ADDSTRING, 0, (LPARAM)L"Plan view (5h + 7d)");
        SendMessageW(c->hMet, CB_SETITEMDATA, idx1, METRIC_AUTO);
        int idx2 = (int)SendMessageW(c->hMet, CB_ADDSTRING, 0, (LPARAM)MetricSelectorName(METRIC_PRIMARY_WINDOW));
        SendMessageW(c->hMet, CB_SETITEMDATA, idx2, METRIC_PRIMARY_WINDOW);
        int idx3 = (int)SendMessageW(c->hMet, CB_ADDSTRING, 0, (LPARAM)MetricSelectorName(METRIC_SECONDARY_WINDOW));
        SendMessageW(c->hMet, CB_SETITEMDATA, idx3, METRIC_SECONDARY_WINDOW);
    }

    for (int i = 0; i < (int)SendMessageW(c->hMet, CB_GETCOUNT, 0, 0); i++)
    {
        if ((int)SendMessageW(c->hMet, CB_GETITEMDATA, i, 0) == curSel)
        {
            SendMessageW(c->hMet, CB_SETCURSEL, i, 0);
            return;
        }
    }
    SendMessageW(c->hMet, CB_SETCURSEL, 0, 0);
}

static int CurMetric(DlgCtx* c)
{
    int i = (int)SendMessageW(c->hMet, CB_GETCURSEL, 0, 0);
    if (i < 0) return METRIC_AUTO;
    return (int)SendMessageW(c->hMet, CB_GETITEMDATA, i, 0);
}

static void UpdateApiKeyVisibility(DlgCtx* c, int providerType)
{
    ProviderType pt = static_cast<ProviderType>(std::clamp(providerType, 0, PROVIDER_COUNT - 1));
    BOOL show = ProviderUsesApiKey(pt);
    std::wstring label = std::wstring(ProviderTypeName(pt)) + L" API key";
    SetWindowTextW(c->hKeyLabel, label.c_str());
    ShowWindow(c->hKeyLabel, show ? SW_SHOW : SW_HIDE);
    ShowWindow(c->hKey, show ? SW_SHOW : SW_HIDE);
    ShowWindow(c->hClear, show ? SW_SHOW : SW_HIDE);
    if (show) SetWindowTextW(c->hKey, L"");
}

static void UpdateStatus(DlgCtx* c)
{
    MonitorSlotConfig cfg = c->cb.getConfig(c->cur);
    QuotaSnapshot snap = c->cb.getSnapshot(c->cur);
    SetWindowTextW(c->hStatus, StatusSummary(cfg, snap).c_str());
}

static void LoadSlot(DlgCtx* c)
{
    MonitorSlotConfig cfg = c->cb.getConfig(c->cur);
    SendMessageW(c->hEn, BM_SETCHECK, cfg.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SetWindowTextW(c->hName, cfg.displayName.c_str());
    ProviderType pt = static_cast<ProviderType>(std::clamp(cfg.providerType, 0, PROVIDER_COUNT - 1));
    SendMessageW(c->hProv, CB_SETCURSEL, static_cast<int>(pt), 0);
    PopMetric(c, pt, cfg.metricSelector);

    bool found = false;
    for (int i = 0; INTERVALS[i] >= 0; i++)
    {
        if (INTERVALS[i] == cfg.refreshIntervalMinutes)
        {
            SendMessageW(c->hInt, CB_SETCURSEL, i, 0);
            found = true;
            break;
        }
    }
    if (!found)
    {
        wchar_t b[16];
        swprintf(b, 16, L"%d", cfg.refreshIntervalMinutes);
        SetWindowTextW(c->hInt, b);
    }

    SetDoubleText(c->hPlanWarn, cfg.planWarnPercent);
    SetDoubleText(c->hPlanCrit, cfg.planCriticalPercent);
    SetDoubleText(c->hBalWarn, cfg.balanceWarnValue);
    SetDoubleText(c->hBalCrit, cfg.balanceCriticalValue);

    UpdateApiKeyVisibility(c, cfg.providerType);
    UpdateStatus(c);
}

static void SaveSlot(DlgCtx* c)
{
    MonitorSlotConfig cfg = c->cb.getConfig(c->cur);
    cfg.enabled = (SendMessageW(c->hEn, BM_GETCHECK, 0, 0) == BST_CHECKED);

    wchar_t name[128] = {};
    GetWindowTextW(c->hName, name, 128);
    cfg.displayName = name;

    int provider = (int)SendMessageW(c->hProv, CB_GETCURSEL, 0, 0);
    if (provider >= 0 && provider < PROVIDER_COUNT) cfg.providerType = provider;
    cfg.metricSelector = CurMetric(c);
    ProviderType pt = static_cast<ProviderType>(std::clamp(cfg.providerType, 0, PROVIDER_COUNT - 1));

    int intervalIdx = (int)SendMessageW(c->hInt, CB_GETCURSEL, 0, 0);
    if (intervalIdx >= 0 && INTERVALS[intervalIdx] >= 0)
        cfg.refreshIntervalMinutes = INTERVALS[intervalIdx];
    else
    {
        wchar_t buf[16] = {};
        GetWindowTextW(c->hInt, buf, 16);
        cfg.refreshIntervalMinutes = std::clamp(_wtoi(buf), 0, 1440);
    }

    cfg.planWarnPercent = std::clamp(GetDoubleText(c->hPlanWarn, DefaultPlanWarnPercent(pt)), 1.0, 100.0);
    cfg.planCriticalPercent = std::clamp(GetDoubleText(c->hPlanCrit, DefaultPlanCriticalPercent(pt)), 0.0, cfg.planWarnPercent);
    cfg.balanceWarnValue = std::max(0.0, GetDoubleText(c->hBalWarn, DefaultBalanceWarnValue(pt)));
    cfg.balanceCriticalValue = std::min(cfg.balanceWarnValue,
        std::max(0.0, GetDoubleText(c->hBalCrit, DefaultBalanceCriticalValue(pt))));

    if (ProviderUsesApiKey(pt))
    {
        wchar_t key[256] = {};
        GetWindowTextW(c->hKey, key, 256);
        if (key[0] != L'\0')
        {
            c->cb.getSecureStore().SaveApiKey(c->cur, key, c->cb.getConfigDir());
            SetWindowTextW(c->hKey, L"");
        }
    }
    else
    {
        c->cb.getSecureStore().RemoveApiKey(c->cur, c->cb.getConfigDir());
    }

    c->cb.setConfig(c->cur, cfg);
    c->dirty = true;
}

static void RebuildList(DlgCtx* c)
{
    SendMessageW(c->hList, LB_RESETCONTENT, 0, 0);
    for (int i = 0; i < 8; i++)
    {
        wchar_t b[32];
        swprintf(b, 32, L"Slot %d", i + 1);
        SendMessageW(c->hList, LB_ADDSTRING, 0, (LPARAM)b);
    }
    SendMessageW(c->hList, LB_SETCURSEL, c->cur, 0);
    InvalidateRect(c->hList, nullptr, TRUE);
}

static void DrawSlotRow(DlgCtx* c, const DRAWITEMSTRUCT* dis)
{
    if (!c || dis->itemID == (UINT)-1) return;
    HDC dc = dis->hDC;
    RECT rc = dis->rcItem;
    int idx = static_cast<int>(dis->itemID);
    MonitorSlotConfig cfg = c->cb.getConfig(idx);
    QuotaSnapshot snap = c->cb.getSnapshot(idx);
    ProviderType pt = static_cast<ProviderType>(std::clamp(cfg.providerType, 0, PROVIDER_COUNT - 1));
    bool selected = (dis->itemState & ODS_SELECTED) != 0;

    HBRUSH bg = CreateSolidBrush(selected ? COL_SELECTED : COL_PANEL);
    FillRect(dc, &rc, bg);
    DeleteObject(bg);

    RECT badge{ rc.left + 10, rc.top + 11, rc.left + 30, rc.top + 31 };
    DrawProviderBadge(dc, badge, pt, c->hSmallFont);

    wchar_t title[80];
    swprintf(title, 80, L"Slot %d", idx + 1);
    if (!cfg.displayName.empty())
        swprintf(title, 80, L"Slot %d  %ls", idx + 1, cfg.displayName.c_str());

    RECT t1{ rc.left + 40, rc.top + 7, rc.right - 8, rc.top + 24 };
    DrawTextLine(dc, title, t1, c->hTextFont, COL_TEXT, DT_LEFT | DT_VCENTER);

    std::wstring detail = cfg.enabled ? ProviderDisplayName(cfg.providerType) : L"Off";
    if (cfg.enabled)
    {
        const wchar_t* st = StatusDisplayText(snap.status);
        detail += st[0] ? (std::wstring(L" - ") + st) : L" - ready";
    }
    RECT t2{ rc.left + 40, rc.top + 25, rc.right - 8, rc.bottom - 4 };
    DrawTextLine(dc, detail, t2, c->hSmallFont, cfg.enabled ? COL_MUTED : RGB(150, 158, 169),
                 DT_LEFT | DT_VCENTER);
}

static void PaintDialog(HWND h, DlgCtx* c)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT client;
    GetClientRect(h, &client);
    FillRect(dc, &client, c->hBgBrush);

    RECT title{ 18, 14, 620, 42 };
    DrawTextLine(dc, L"AI Quota Monitor", title, c->hTitleFont, COL_TEXT, DT_LEFT | DT_VCENTER);
    RECT sub{ 20, 39, 620, 58 };
    DrawTextLine(dc, L"Configure taskbar quota instruments for each provider.", sub,
                 c->hSmallFont, COL_MUTED, DT_LEFT | DT_VCENTER);

    RECT leftPanel{ 14, 68, 232, 424 };
    RECT rightPanel{ 244, 68, 742, 424 };
    FillRoundRect(dc, leftPanel, COL_PANEL, COL_BORDER, 12);
    FillRoundRect(dc, rightPanel, COL_PANEL, COL_BORDER, 12);

    RECT leftTitle{ 28, 77, 210, 96 };
    DrawTextLine(dc, L"Slots", leftTitle, c->hHeaderFont, COL_TEXT, DT_LEFT | DT_VCENTER);

    RECT rightTitle{ 262, 77, 640, 96 };
    DrawTextLine(dc, L"Selected monitor", rightTitle, c->hHeaderFont, COL_TEXT, DT_LEFT | DT_VCENTER);

    RECT foot{ 20, 436, 500, 460 };
    DrawTextLine(dc, L"Use TrafficMonitor display settings to choose which slot items are visible.",
                 foot, c->hSmallFont, COL_MUTED, DT_LEFT | DT_VCENTER);

    EndPaint(h, &ps);
}

static void DestroyResources(DlgCtx* c)
{
    if (!c) return;
    if (c->hTitleFont) DeleteObject(c->hTitleFont);
    if (c->hHeaderFont) DeleteObject(c->hHeaderFont);
    if (c->hTextFont) DeleteObject(c->hTextFont);
    if (c->hSmallFont) DeleteObject(c->hSmallFont);
    if (c->hBgBrush) DeleteObject(c->hBgBrush);
    if (c->hPanelBrush) DeleteObject(c->hPanelBrush);
    c->hTitleFont = c->hHeaderFont = c->hTextFont = c->hSmallFont = nullptr;
    c->hBgBrush = c->hPanelBrush = nullptr;
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    DlgCtx* c = (DlgCtx*)GetWindowLongPtrW(h, GWLP_USERDATA);

    switch (m)
    {
    case WM_CREATE:
    {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)l;
        c = (DlgCtx*)cs->lpCreateParams;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)c);

        HINSTANCE hi = (HINSTANCE)GetWindowLongPtrW(h, GWLP_HINSTANCE);
        c->hTitleFont = MakeFont(15, FW_SEMIBOLD);
        c->hHeaderFont = MakeFont(10, FW_SEMIBOLD);
        c->hTextFont = MakeFont(9, FW_NORMAL);
        c->hSmallFont = MakeFont(8, FW_NORMAL);
        c->hBgBrush = CreateSolidBrush(COL_BG);
        c->hPanelBrush = CreateSolidBrush(COL_PANEL);

        c->hList = CreateWindowExW(0, L"LISTBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
            26, 102, 194, 306, h, (HMENU)CID_LIST, hi, nullptr);
        SetFont(c->hList, c->hTextFont);
        SendMessageW(c->hList, LB_SETITEMHEIGHT, 0, 44);

        c->hEn = CreateWindowExW(0, L"BUTTON", L"Show this monitor",
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
            262, 104, 180, 22, h, (HMENU)CID_ENABLE, hi, nullptr);
        SetFont(c->hEn, c->hTextFont);

        MakeLabel(h, hi, L"Name", 262, 138, 80, 18, c->hSmallFont);
        c->hName = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP,
            262, 158, 178, 24, h, (HMENU)CID_NAME, hi, nullptr);
        SetFont(c->hName, c->hTextFont);

        MakeLabel(h, hi, L"Provider", 462, 138, 92, 18, c->hSmallFont);
        c->hProv = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_TABSTOP,
            462, 158, 220, 230, h, (HMENU)CID_PROVIDER, hi, nullptr);
        SetFont(c->hProv, c->hTextFont);
        SendMessageW(c->hProv, CB_ADDSTRING, 0, (LPARAM)L"Claude Code");
        SendMessageW(c->hProv, CB_ADDSTRING, 0, (LPARAM)L"OpenAI Codex");
        SendMessageW(c->hProv, CB_ADDSTRING, 0, (LPARAM)L"DeepSeek");
        SendMessageW(c->hProv, CB_ADDSTRING, 0, (LPARAM)L"MiniMax");
        SendMessageW(c->hProv, CB_ADDSTRING, 0, (LPARAM)L"GLM");
        SendMessageW(c->hProv, CB_ADDSTRING, 0, (LPARAM)L"MiMo");
        SendMessageW(c->hProv, CB_ADDSTRING, 0, (LPARAM)L"Gemini");
        SendMessageW(c->hProv, CB_ADDSTRING, 0, (LPARAM)L"Kimi");

        MakeLabel(h, hi, L"Metric", 262, 194, 80, 18, c->hSmallFont);
        c->hMet = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_TABSTOP,
            262, 214, 178, 150, h, (HMENU)CID_METRIC, hi, nullptr);
        SetFont(c->hMet, c->hTextFont);

        MakeLabel(h, hi, L"Refresh", 462, 194, 92, 18, c->hSmallFont);
        c->hInt = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | CBS_DROPDOWN | WS_TABSTOP,
            462, 214, 164, 160, h, (HMENU)CID_INTERVAL, hi, nullptr);
        SetFont(c->hInt, c->hTextFont);
        for (int i = 0; INTERVAL_NAMES[i]; i++)
            SendMessageW(c->hInt, CB_ADDSTRING, 0, (LPARAM)INTERVAL_NAMES[i]);

        c->hRefresh = CreateWindowExW(0, L"BUTTON", L"Refresh now",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            462, 246, 164, 26, h, (HMENU)CID_REFRESH, hi, nullptr);
        SetFont(c->hRefresh, c->hTextFont);

        MakeLabel(h, hi, L"Plan warn / red %", 262, 246, 140, 18, c->hSmallFont);
        c->hPlanWarn = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP,
            262, 266, 70, 24, h, (HMENU)CID_PLAN_WARN, hi, nullptr);
        SetFont(c->hPlanWarn, c->hTextFont);
        c->hPlanCrit = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP,
            340, 266, 70, 24, h, (HMENU)CID_PLAN_CRIT, hi, nullptr);
        SetFont(c->hPlanCrit, c->hTextFont);

        MakeLabel(h, hi, L"Balance warn / red", 426, 278, 140, 18, c->hSmallFont);
        c->hBalWarn = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP,
            426, 298, 70, 24, h, (HMENU)CID_BAL_WARN, hi, nullptr);
        SetFont(c->hBalWarn, c->hTextFont);
        c->hBalCrit = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP,
            504, 298, 70, 24, h, (HMENU)CID_BAL_CRIT, hi, nullptr);
        SetFont(c->hBalCrit, c->hTextFont);

        c->hKeyLabel = MakeLabel(h, hi, L"Provider API key", 262, 326, 140, 18, c->hSmallFont);
        c->hKey = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_BORDER | ES_PASSWORD | ES_AUTOHSCROLL | WS_TABSTOP,
            262, 346, 178, 24, h, (HMENU)CID_KEY, hi, nullptr);
        SetFont(c->hKey, c->hTextFont);
        c->hClear = CreateWindowExW(0, L"BUTTON", L"Clear key",
            WS_CHILD | WS_TABSTOP,
            448, 345, 86, 25, h, (HMENU)CID_CLEAR, hi, nullptr);
        SetFont(c->hClear, c->hTextFont);

        MakeLabel(h, hi, L"Status", 262, 378, 80, 18, c->hSmallFont);
        c->hStatus = CreateWindowExW(WS_EX_TRANSPARENT, L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | SS_LEFT,
            262, 396, 430, 22, h, (HMENU)CID_STATUS, hi, nullptr);
        SetFont(c->hStatus, c->hSmallFont);

        HWND ok = CreateWindowExW(0, L"BUTTON", L"Save", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP,
            584, 436, 74, 27, h, (HMENU)CID_OKBTN, hi, nullptr);
        SetFont(ok, c->hTextFont);
        HWND cancel = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            668, 436, 74, 27, h, (HMENU)CID_CANCELBTN, hi, nullptr);
        SetFont(cancel, c->hTextFont);

        RebuildList(c);
        LoadSlot(c);
        return 0;
    }
    case WM_PAINT:
        PaintDialog(h, c);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    {
        HDC dc = (HDC)w;
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, COL_TEXT);
        return (LRESULT)(c ? c->hPanelBrush : GetStockObject(WHITE_BRUSH));
    }
    case WM_MEASUREITEM:
    {
        MEASUREITEMSTRUCT* mi = (MEASUREITEMSTRUCT*)l;
        if (mi->CtlID == CID_LIST)
        {
            mi->itemHeight = 44;
            return TRUE;
        }
        break;
    }
    case WM_DRAWITEM:
    {
        DRAWITEMSTRUCT* dis = (DRAWITEMSTRUCT*)l;
        if (dis->CtlID == CID_LIST)
        {
            DrawSlotRow(c, dis);
            return TRUE;
        }
        break;
    }
    case WM_COMMAND:
    {
        WORD id = LOWORD(w);
        if (id == CID_LIST && HIWORD(w) == LBN_SELCHANGE)
        {
            SaveSlot(c);
            c->cur = (int)SendMessageW(c->hList, LB_GETCURSEL, 0, 0);
            if (c->cur < 0) c->cur = 0;
            RebuildList(c);
            LoadSlot(c);
        }
        else if (id == CID_PROVIDER && HIWORD(w) == CBN_SELCHANGE)
        {
            int provider = (int)SendMessageW(c->hProv, CB_GETCURSEL, 0, 0);
            ProviderType pt = static_cast<ProviderType>(std::clamp(provider, 0, PROVIDER_COUNT - 1));
            PopMetric(c, pt, METRIC_AUTO);
            LoadThresholdDefaults(c, pt);
            UpdateApiKeyVisibility(c, provider);
            c->dirty = true;
            InvalidateRect(c->hList, nullptr, TRUE);
        }
        else if (id == CID_REFRESH)
        {
            SaveSlot(c);
            c->cb.refreshNow(c->cur);
            LoadSlot(c);
            RebuildList(c);
        }
        else if (id == CID_CLEAR)
        {
            c->cb.getSecureStore().RemoveApiKey(c->cur, c->cb.getConfigDir());
            SetWindowTextW(c->hKey, L"");
            MessageBoxW(h, L"Provider API key cleared.", L"Key cleared", MB_OK | MB_ICONINFORMATION);
        }
        else if (id == CID_OKBTN)
        {
            SaveSlot(c);
            if (c->dirty) c->cb.saveAll();
            c->done = true;
            DestroyWindow(h);
        }
        else if (id == CID_CANCELBTN)
        {
            c->done = true;
            DestroyWindow(h);
        }
        return 0;
    }
    case WM_CLOSE:
        if (c) c->done = true;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        DestroyResources(c);
        if (c) c->done = true;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

ITMPlugin::OptionReturn ShowQuotaConfigDialog(void* hParent, SlotConfigCallbacks cb)
{
    HINSTANCE hi = GetModuleHandleW(nullptr);
    static const wchar_t* CLS = L"AIQuotaCfgWnd3";
    static bool registered = false;
    if (!registered)
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = hi;
        wc.lpszClassName = CLS;
        wc.hbrBackground = nullptr;
        wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
        RegisterClassW(&wc);
        registered = true;
    }

    DlgCtx ctx;
    ctx.cb = cb;

    HWND parent = static_cast<HWND>(hParent);
    HWND hWnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, CLS,
        L"AI Quota Monitor - Options",
        WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, 770, 505,
        parent, nullptr, hi, &ctx);

    if (parent) EnableWindow(parent, FALSE);
    MSG msg;
    while (!ctx.done && GetMessageW(&msg, nullptr, 0, 0))
    {
        if (!IsDialogMessageW(hWnd, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (parent)
    {
        EnableWindow(parent, TRUE);
        SetForegroundWindow(parent);
    }

    return ctx.dirty ? ITMPlugin::OR_OPTION_CHANGED : ITMPlugin::OR_OPTION_UNCHANGED;
}
