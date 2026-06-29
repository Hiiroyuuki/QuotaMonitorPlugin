#pragma once
#include "PluginInterface.h"
#include "QuotaTypes.h"
#include <string>

class QuotaMonitorPlugin;

// ============================================================================
// QuotaMonitorSlotItem — one custom-drawn IPluginItem per slot (0..7).
// GetItemId() stable: "AIQuotaSlot01" .. "AIQuotaSlot08".
// ============================================================================
class QuotaMonitorSlotItem : public IPluginItem
{
public:
    QuotaMonitorSlotItem();
    void Init(int slotIndex, QuotaMonitorPlugin* plugin);

    const wchar_t* GetItemName()           const override;
    const wchar_t* GetItemId()             const override;
    const wchar_t* GetItemLableText()      const override;
    const wchar_t* GetItemValueText()      const override;
    const wchar_t* GetItemValueSampleText()const override;

    bool IsCustomDraw() const override { return true; }
    int  GetItemWidth() const override { return 170; }
    int  GetItemWidthEx(void* hDC) const override;
    void DrawItem(void* hDC, int x, int y, int w, int h, bool dark_mode) override;

    int OnMouseEvent(MouseEventType type, int x, int y, void* hWnd, int flag) override;

private:
    int  m_slotIndex;
    QuotaMonitorPlugin* m_plugin;
    mutable std::wstring m_name;   // cached
    mutable std::wstring m_id;     // cached
    mutable std::wstring m_label;  // cached: e.g. "OpenAI", "Claude", "DS"
    mutable std::wstring m_value;  // cached: e.g. "5h 62%", "\xA5 110.00"
    mutable std::wstring m_sample; // stable width hint
};
