#include "pch.h"
#include "ProviderIcons.h"
#include "resource.h"
#include <propidl.h>
#include <gdiplus.h>
#include <objidl.h>
#include <memory>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")

namespace {

using namespace Gdiplus;

ULONG_PTR g_gdiplusToken = 0;

int ResourceIdForProvider(ProviderType provider)
{
    switch (provider)
    {
    case ProviderType::Claude:   return IDR_ICON_CLAUDE;
    case ProviderType::OpenAI:   return IDR_ICON_OPENAI;
    case ProviderType::DeepSeek: return IDR_ICON_DEEPSEEK;
    case ProviderType::MiniMax:  return IDR_ICON_MINIMAX;
    case ProviderType::GLM:      return IDR_ICON_GLM;
    case ProviderType::MiMo:     return IDR_ICON_MIMO;
    case ProviderType::Gemini:   return IDR_ICON_GEMINI;
    case ProviderType::Kimi:     return IDR_ICON_KIMI;
    default:                     return 0;
    }
}

bool EnsureGdiplus()
{
    if (g_gdiplusToken != 0) return true;
    GdiplusStartupInput input;
    return GdiplusStartup(&g_gdiplusToken, &input, nullptr) == Ok;
}

std::unique_ptr<Bitmap> LoadBitmapFromResource(int resourceId)
{
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&LoadBitmapFromResource),
                       &module);
    if (!module) return nullptr;

    HRSRC res = FindResourceW(module, MAKEINTRESOURCEW(resourceId), MAKEINTRESOURCEW(10));
    if (!res) return nullptr;

    HGLOBAL loaded = LoadResource(module, res);
    DWORD size = SizeofResource(module, res);
    if (!loaded || size == 0) return nullptr;

    void* data = LockResource(loaded);
    if (!data) return nullptr;

    HGLOBAL copy = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!copy) return nullptr;
    void* dest = GlobalLock(copy);
    if (!dest)
    {
        GlobalFree(copy);
        return nullptr;
    }
    memcpy(dest, data, size);
    GlobalUnlock(copy);

    IStream* stream = nullptr;
    if (CreateStreamOnHGlobal(copy, TRUE, &stream) != S_OK)
    {
        GlobalFree(copy);
        return nullptr;
    }

    std::unique_ptr<Bitmap> bitmap(Bitmap::FromStream(stream));
    stream->Release();
    if (!bitmap || bitmap->GetLastStatus() != Ok)
        return nullptr;
    return bitmap;
}

Bitmap* GetCachedProviderBitmap(ProviderType provider)
{
    static std::unique_ptr<Bitmap> cache[PROVIDER_COUNT];
    int idx = static_cast<int>(provider);
    if (idx < 0 || idx >= PROVIDER_COUNT) return nullptr;

    if (!cache[idx])
    {
        int resourceId = ResourceIdForProvider(provider);
        if (resourceId > 0)
            cache[idx] = LoadBitmapFromResource(resourceId);
    }
    return cache[idx].get();
}

void DrawFallback(HDC dc, ProviderType provider, const RECT& rc, bool darkMode)
{
    COLORREF bg = darkMode ? RGB(58, 65, 76) : RGB(232, 237, 245);
    COLORREF fg = darkMode ? RGB(245, 247, 250) : RGB(36, 43, 52);
    HBRUSH brush = CreateSolidBrush(bg);
    HPEN pen = CreatePen(PS_SOLID, 1, darkMode ? RGB(78, 86, 98) : RGB(212, 220, 231));
    HBRUSH oldBrush = (HBRUSH)SelectObject(dc, brush);
    HPEN oldPen = (HPEN)SelectObject(dc, pen);
    Ellipse(dc, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);

    const wchar_t* label = L"?";
    switch (provider)
    {
    case ProviderType::Claude: label = L"C"; break;
    case ProviderType::OpenAI: label = L"O"; break;
    case ProviderType::DeepSeek: label = L"D"; break;
    case ProviderType::MiniMax: label = L"M"; break;
    case ProviderType::GLM: label = L"G"; break;
    case ProviderType::MiMo: label = L"m"; break;
    case ProviderType::Gemini: label = L"Ge"; break;
    case ProviderType::Kimi: label = L"K"; break;
    default: break;
    }

    HFONT font = CreateFontW(-MulDiv(8, GetDeviceCaps(dc, LOGPIXELSY), 72),
        0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HFONT oldFont = (HFONT)SelectObject(dc, font);
    SetTextColor(dc, fg);
    SetBkMode(dc, TRANSPARENT);
    RECT textRc = rc;
    DrawTextW(dc, label, -1, &textRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, oldFont);
    DeleteObject(font);
}

} // namespace

namespace ProviderIcons
{

void Draw(HDC dc, ProviderType provider, const RECT& rc, bool darkMode)
{
    if (!dc || rc.right <= rc.left || rc.bottom <= rc.top)
        return;

    if (!EnsureGdiplus())
    {
        DrawFallback(dc, provider, rc, darkMode);
        return;
    }

    Bitmap* bitmap = GetCachedProviderBitmap(provider);
    if (!bitmap)
    {
        DrawFallback(dc, provider, rc, darkMode);
        return;
    }

    Graphics graphics(dc);
    graphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    graphics.SetSmoothingMode(SmoothingModeAntiAlias);
    graphics.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    graphics.DrawImage(bitmap,
        static_cast<INT>(rc.left), static_cast<INT>(rc.top),
        static_cast<INT>(rc.right - rc.left), static_cast<INT>(rc.bottom - rc.top));
}

} // namespace ProviderIcons
