#include "pch.h"
#include "QuotaSlotItem.h"
#include "QuotaMonitorPlugin.h"
#include "ProviderIcons.h"
#include <algorithm>

namespace {

static int FontHeight(HDC dc, int pt)
{
    return -MulDiv(pt, GetDeviceCaps(dc, LOGPIXELSY), 72);
}

static HFONT MakeUiFont(HDC dc, int pt, int weight)
{
    return CreateFontW(FontHeight(dc, pt), 0, 0, 0, weight, FALSE, FALSE, FALSE,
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

static COLORREF MainText(bool darkMode)
{
    return darkMode ? RGB(238, 242, 247) : RGB(28, 34, 42);
}

static COLORREF MutedText(bool darkMode)
{
    return darkMode ? RGB(156, 166, 178) : RGB(102, 113, 127);
}

static COLORREF TrackColor(bool darkMode)
{
    return darkMode ? RGB(67, 73, 82) : RGB(218, 225, 233);
}

static COLORREF WarnColor(bool darkMode)
{
    return darkMode ? RGB(255, 203, 95) : RGB(184, 119, 24);
}

static COLORREF CriticalColor(bool)
{
    return RGB(220, 70, 70);
}

static COLORREF ValueColor(double value, double warn, double critical, bool darkMode)
{
    if (value <= critical) return CriticalColor(darkMode);
    if (value <= warn) return WarnColor(darkMode);
    return MainText(darkMode);
}

static COLORREF HealthColor(double remaining, double warn, double critical)
{
    if (remaining <= critical) return RGB(218, 82, 76);
    if (remaining <= warn) return RGB(225, 159, 57);
    return RGB(43, 169, 118);
}

static double ClampPercent(double value)
{
    return std::max(0.0, std::min(100.0, value));
}

static double RemainingPercent(const QuotaMetric& metric)
{
    if (metric.remainingPercent > 0.0 || metric.usedPercent >= 100.0)
        return ClampPercent(metric.remainingPercent);
    return ClampPercent(100.0 - metric.usedPercent);
}

static std::wstring PercentText(double value)
{
    wchar_t buf[24];
    swprintf(buf, 24, L"%.0f%%", ClampPercent(value));
    return buf;
}

static std::wstring MetricShortLabel(const QuotaMetric& metric, int index)
{
    if (metric.key.find(L"five") != std::wstring::npos ||
        metric.key.find(L"primary") != std::wstring::npos)
        return L"5h";
    if (metric.key.find(L"seven") != std::wstring::npos ||
        metric.key.find(L"secondary") != std::wstring::npos)
        return L"7d";
    return index == 0 ? L"5h" : L"7d";
}

static int Weekday(int y, int m, int d)
{
    if (m < 3) { m += 12; y--; }
    int k = y % 100;
    int j = y / 100;
    int h = (d + (13 * (m + 1)) / 5 + k + k / 4 + j / 4 + 5 * j) % 7;
    return (h + 6) % 7; // 0=Sunday
}

static std::wstring FormatResetDay(const SYSTEMTIME& st)
{
    if (st.wYear == 0) return L"--";
    static const wchar_t* days[] = { L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat" };
    int wd = Weekday(st.wYear, st.wMonth, st.wDay);
    wchar_t buf[48];
    swprintf(buf, 48, L"%ls %02d:%02d", days[std::clamp(wd, 0, 6)], st.wHour, st.wMinute);
    return buf;
}

static void DrawTextLine(HDC dc, const std::wstring& text, RECT rc, COLORREF color,
                         HFONT font, UINT format)
{
    HFONT oldFont = (HFONT)SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text.c_str(), -1, &rc, format | DT_END_ELLIPSIS | DT_SINGLELINE);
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

static void DrawHealthBar(HDC dc, int x, int y, int w, int h, double pct,
                          double warn, double critical, bool darkMode)
{
    RECT track{ x, y, x + w, y + h };
    HBRUSH trackBrush = CreateSolidBrush(TrackColor(darkMode));
    FillRect(dc, &track, trackBrush);
    DeleteObject(trackBrush);

    int fillW = std::max(1, static_cast<int>(w * ClampPercent(pct) / 100.0));
    RECT fill{ x, y, x + fillW, y + h };
    HBRUSH fillBrush = CreateSolidBrush(HealthColor(pct, warn, critical));
    FillRect(dc, &fill, fillBrush);
    DeleteObject(fillBrush);
}

static std::wstring PlanMainText(const QuotaSnapshot& snap)
{
    if (snap.metrics.empty()) return snap.displayText.empty() ? L"--" : snap.displayText;

    const QuotaMetric& m0 = snap.metrics[0];
    std::wstring text = MetricShortLabel(m0, 0) + L": " + PercentText(RemainingPercent(m0));
    if (snap.metrics.size() > 1)
    {
        const QuotaMetric& m1 = snap.metrics[1];
        text += L"   " + MetricShortLabel(m1, 1) + L": " + PercentText(RemainingPercent(m1));
    }
    return text;
}

static std::wstring PlanResetText(const QuotaSnapshot& snap)
{
    if (snap.metrics.empty()) return L"reset --";
    std::wstring text = L"reset " + FormatResetDay(snap.metrics[0].resetAt);
    if (snap.metrics.size() > 1 && snap.metrics[1].resetAt.wYear != 0)
        text += L" / " + FormatResetDay(snap.metrics[1].resetAt);
    return text;
}

static std::wstring BalanceMainText(const QuotaSnapshot& snap)
{
    if (!snap.displayText.empty() && snap.status == QueryStatus::Ready)
        return snap.displayText;
    if (!snap.displayTextPrev.empty())
        return snap.displayTextPrev;
    return snap.displayText.empty() ? L"--" : snap.displayText;
}

static int DrawSegment(HDC dc, int x, RECT rc, const std::wstring& text,
                       COLORREF color, HFONT font)
{
    HFONT oldFont = (HFONT)SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    SIZE sz{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &sz);
    RECT tr{ x, rc.top, static_cast<LONG>(std::min(static_cast<int>(rc.right), x + static_cast<int>(sz.cx) + 2)), rc.bottom };
    DrawTextW(dc, text.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, oldFont);
    return x + static_cast<int>(sz.cx);
}

static bool DrawPlanValues(HDC dc, const QuotaSnapshot& snap, const MonitorSlotConfig& cfg,
                           RECT rc, HFONT font, bool darkMode)
{
    if (snap.metrics.empty()) return false;
    int cx = rc.left;
    for (size_t i = 0; i < snap.metrics.size() && i < 2; i++)
    {
        const QuotaMetric& m = snap.metrics[i];
        double remain = RemainingPercent(m);
        std::wstring label = MetricShortLabel(m, static_cast<int>(i)) + L": ";
        std::wstring value = PercentText(remain);
        if (i > 0) cx = DrawSegment(dc, cx, rc, L"   ", MutedText(darkMode), font);
        cx = DrawSegment(dc, cx, rc, label, MutedText(darkMode), font);
        cx = DrawSegment(dc, cx, rc, value,
                         ValueColor(remain, cfg.planWarnPercent, cfg.planCriticalPercent, darkMode),
                         font);
        if (cx >= rc.right) break;
    }
    return true;
}

} // namespace

QuotaMonitorSlotItem::QuotaMonitorSlotItem()
    : m_slotIndex(0), m_plugin(nullptr)
{}

void QuotaMonitorSlotItem::Init(int slotIndex, QuotaMonitorPlugin* plugin)
{
    m_slotIndex = slotIndex;
    m_plugin    = plugin;

    wchar_t buf[64];
    swprintf(buf, 64, L"AI Quota Slot %02d", slotIndex + 1);
    m_name = buf;
    swprintf(buf, 64, L"AIQuotaSlot%02d", slotIndex + 1);
    m_id   = buf;
    m_label  = L"--";
    m_value  = L"--";
    m_sample = L"O 5h 88%  7d 92% reset Tue 14:30";
}

// ============================================================================
// Native-format label: short provider name, or "--" when unconfigured.
// ============================================================================
const wchar_t* QuotaMonitorSlotItem::GetItemLableText() const
{
    if (!m_plugin) { m_label = L"--"; return m_label.c_str(); }

    MonitorSlotConfig cfg = m_plugin->GetSlotConfig(m_slotIndex);
    if (!cfg.enabled) { m_label = L"--"; return m_label.c_str(); }

    ProviderType pt = static_cast<ProviderType>(std::clamp(cfg.providerType, 0, PROVIDER_COUNT - 1));
    m_label = ProviderTypeName(pt);
    return m_label.c_str();
}

// ============================================================================
// Native-format value: compact metric display.
//   OpenAI / Claude:  "5h 62% reset 14:30"
//   DeepSeek:          "¥ 110.00"
//   Error states:      "refreshing", "net-error", "unauthorized", etc.
// ============================================================================
const wchar_t* QuotaMonitorSlotItem::GetItemValueText() const
{
    if (!m_plugin) { m_value = L"--"; return m_value.c_str(); }

    MonitorSlotConfig cfg = m_plugin->GetSlotConfig(m_slotIndex);
    if (!cfg.enabled) { m_value = L"not configured"; return m_value.c_str(); }

    QuotaSnapshot snap = m_plugin->GetSnapshot(m_slotIndex);

    // Error / loading states
    if (snap.status == QueryStatus::Loading)
    {
        m_value = L"refreshing";
        return m_value.c_str();
    }
    if (snap.sourceKind == SourceKind::SubscriptionQuota && snap.status == QueryStatus::Ready)
    {
        m_value = PlanMainText(snap);
        return m_value.c_str();
    }
    if (!snap.displayText.empty() && snap.status == QueryStatus::Ready)
    {
        // Use pre-formatted displayText from the provider, but prepend a
        // compact metric prefix for readability.
        wchar_t prefix[32] = {};
        const wchar_t* msLabel = m_plugin->GetMetricSelectorLabel(m_slotIndex);
        if (msLabel && msLabel[0])
        {
            swprintf(prefix, 32, L"%ls ", msLabel);
            m_value = prefix + snap.displayText;
        }
        else
        {
            m_value = snap.displayText;
        }
        return m_value.c_str();
    }
    // Stale: keep last value but note it
    if (snap.status == QueryStatus::Stale && snap.everSucceeded)
    {
        wchar_t prefix[32] = {};
        const wchar_t* msLabel = m_plugin->GetMetricSelectorLabel(m_slotIndex);
        if (msLabel && msLabel[0])
        {
            swprintf(prefix, 32, L"%ls ", msLabel);
            m_value = prefix + snap.displayTextPrev;
        }
        else
        {
            m_value = snap.displayTextPrev;
        }
        if (m_value.empty()) m_value = L"stale";
        return m_value.c_str();
    }
    // Error: show status text but keep last value accessible
    if (snap.everSucceeded && !snap.displayTextPrev.empty())
    {
        m_value = snap.displayTextPrev + L" !";
        return m_value.c_str();
    }
    m_value = StatusDisplayText(snap.status);
    return m_value.c_str();
}

// ============================================================================
// Sample text — wide enough to prevent taskbar jitter on value changes.
// ============================================================================
const wchar_t* QuotaMonitorSlotItem::GetItemValueSampleText() const
{
    return m_sample.c_str();
}

const wchar_t* QuotaMonitorSlotItem::GetItemName()  const { return m_name.c_str(); }
const wchar_t* QuotaMonitorSlotItem::GetItemId()    const { return m_id.c_str(); }

int QuotaMonitorSlotItem::GetItemWidthEx(void* hDC) const
{
    if (!m_plugin || !hDC) return GetItemWidth();

    MonitorSlotConfig cfg = m_plugin->GetSlotConfig(m_slotIndex);
    if (!cfg.enabled) return 88;

    HDC dc = static_cast<HDC>(hDC);
    QuotaSnapshot snap = m_plugin->GetSnapshot(m_slotIndex);
    ProviderType pt = static_cast<ProviderType>(std::clamp(cfg.providerType, 0, PROVIDER_COUNT - 1));

    std::wstring probe;
    if (snap.status == QueryStatus::Loading)
        probe = L"refreshing";
    else if (!ProviderUsesPlanQuota(pt))
        probe = BalanceMainText(snap);
    else
        probe = L"5h 88%   7d 92%";

    HFONT font = MakeUiFont(dc, 10, FW_SEMIBOLD);
    HFONT oldFont = (HFONT)SelectObject(dc, font);
    SIZE sz{};
    GetTextExtentPoint32W(dc, probe.c_str(), static_cast<int>(probe.size()), &sz);
    SelectObject(dc, oldFont);
    DeleteObject(font);

    int base = ProviderUsesPlanQuota(pt) ? 184 : 138;
    return std::max(base, static_cast<int>(sz.cx) + 44);
}

void QuotaMonitorSlotItem::DrawItem(void* hDC, int x, int y, int w, int h, bool dark_mode)
{
    if (!hDC) return;
    HDC dc = static_cast<HDC>(hDC);
    int saved = SaveDC(dc);

    HFONT mainFont = MakeUiFont(dc, h >= 30 ? 10 : 9, FW_SEMIBOLD);
    HFONT smallFont = MakeUiFont(dc, h >= 30 ? 8 : 7, FW_NORMAL);

    MonitorSlotConfig cfg;
    QuotaSnapshot snap;
    bool configured = false;
    if (m_plugin)
    {
        cfg = m_plugin->GetSlotConfig(m_slotIndex);
        configured = cfg.enabled;
        snap = m_plugin->GetSnapshot(m_slotIndex);
    }

    ProviderType pt = static_cast<ProviderType>(std::clamp(cfg.providerType, 0, PROVIDER_COUNT - 1));

    RECT bgRc{ x, y + 1, x + w - 1, y + h - 1 };
    FillRoundRect(dc, bgRc,
        dark_mode ? RGB(31, 36, 43) : RGB(248, 250, 253),
        dark_mode ? RGB(49, 56, 66) : RGB(224, 230, 239),
        8);

    int icon = std::max(16, std::min(24, h - 6));
    RECT badge{ x + 4, y + (h - icon) / 2, x + 4 + icon, y + (h - icon) / 2 + icon };
    ProviderIcons::Draw(dc, pt, badge, dark_mode);

    int tx = badge.right + 6;
    int top = y + std::max(1, (h - 30) / 2);
    RECT mainRc{ tx, top, x + w - 2, top + 15 };
    RECT subRc{ tx, top + 14, x + w - 2, y + h - 2 };

    std::wstring mainText;
    std::wstring subText;
    COLORREF mainColor = MainText(dark_mode);
    COLORREF subColor = MutedText(dark_mode);
    double barPct = 0.0;
    bool drawBar = false;

    if (!configured)
    {
        mainText = L"disabled";
        subText = L"slot off";
        mainColor = MutedText(dark_mode);
    }
    else if (snap.status == QueryStatus::Loading)
    {
        mainText = L"refreshing";
        subText = snap.everSucceeded ? L"updating quota" : L"contacting provider";
        mainColor = ProviderAccent(pt);
    }
    else if (snap.status != QueryStatus::Ready && !snap.everSucceeded)
    {
        mainText = StatusDisplayText(snap.status);
        subText = L"click to retry";
        mainColor = StatusColor(snap.status);
    }
    else if (!ProviderUsesPlanQuota(pt))
    {
        mainText = BalanceMainText(snap);
        subText = snap.status == QueryStatus::Ready ? L"balance" : StatusDisplayText(snap.status);
        if (!snap.metrics.empty() && snap.metrics[0].metricKind == MetricKind::Currency)
            mainColor = ValueColor(snap.metrics[0].remainingValue, cfg.balanceWarnValue,
                                   cfg.balanceCriticalValue, dark_mode);
    }
    else
    {
        mainText = PlanMainText(snap);
        subText = PlanResetText(snap);
        if (!snap.metrics.empty())
        {
            barPct = RemainingPercent(snap.metrics[0]);
            drawBar = true;
        }
        if (snap.status == QueryStatus::Stale)
            subText = L"stale  " + subText;
    }

    bool drewMain = false;
    if (ProviderUsesPlanQuota(pt) && snap.status == QueryStatus::Ready && !snap.metrics.empty())
        drewMain = DrawPlanValues(dc, snap, cfg, mainRc, mainFont, dark_mode);
    if (!drewMain)
        DrawTextLine(dc, mainText, mainRc, mainColor, mainFont, DT_LEFT | DT_VCENTER);
    DrawTextLine(dc, subText, subRc, subColor, smallFont, DT_LEFT | DT_VCENTER);

    if (drawBar && h >= 28)
        DrawHealthBar(dc, tx, y + h - 3, std::max(24, w - (tx - x) - 4), 2,
                      barPct, cfg.planWarnPercent, cfg.planCriticalPercent, dark_mode);

    DeleteObject(mainFont);
    DeleteObject(smallFont);
    RestoreDC(dc, saved);
}

// ============================================================================
// Mouse — left-click triggers force refresh
// ============================================================================
int QuotaMonitorSlotItem::OnMouseEvent(MouseEventType type, int, int, void* hWnd, int)
{
    if (!m_plugin) return 0;
    if (type == MT_LCLICKED)
    {
        m_plugin->HandleSlotClick(m_slotIndex);
        if (hWnd)
            InvalidateRect(static_cast<HWND>(hWnd), nullptr, FALSE);
        return 1;
    }
    return 0; // right-click → host menu
}
