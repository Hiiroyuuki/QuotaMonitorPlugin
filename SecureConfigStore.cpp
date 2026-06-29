#include "pch.h"
#include "SecureConfigStore.h"
#include <wincrypt.h>
#include <vector>

#pragma comment(lib, "crypt32.lib")

// ============================================================================
// Ini path
// ============================================================================
std::wstring SecureConfigStore::IniPath(const std::wstring& configDir)
{
    return configDir + L"\\AIQuotaMonitor.ini";
}

// ============================================================================
// Base64 (simple inline impl — no external deps)
// ============================================================================
static const char B64_CHARS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string SecureConfigStore::Base64Encode(const std::vector<BYTE>& data)
{
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 2 < data.size())
    {
        unsigned long val = (static_cast<unsigned long>(data[i]) << 16) |
                            (static_cast<unsigned long>(data[i+1]) << 8) |
                             static_cast<unsigned long>(data[i+2]);
        out += B64_CHARS[(val >> 18) & 0x3F];
        out += B64_CHARS[(val >> 12) & 0x3F];
        out += B64_CHARS[(val >> 6)  & 0x3F];
        out += B64_CHARS[ val        & 0x3F];
        i += 3;
    }
    size_t rem = data.size() - i;
    if (rem == 1)
    {
        unsigned long val = static_cast<unsigned long>(data[i]) << 16;
        out += B64_CHARS[(val >> 18) & 0x3F];
        out += B64_CHARS[(val >> 12) & 0x3F];
        out += '=';
        out += '=';
    }
    else if (rem == 2)
    {
        unsigned long val = (static_cast<unsigned long>(data[i]) << 16) |
                            (static_cast<unsigned long>(data[i+1]) << 8);
        out += B64_CHARS[(val >> 18) & 0x3F];
        out += B64_CHARS[(val >> 12) & 0x3F];
        out += B64_CHARS[(val >> 6)  & 0x3F];
        out += '=';
    }
    return out;
}

static int B64Index(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

std::vector<BYTE> SecureConfigStore::Base64Decode(const std::string& input)
{
    std::vector<BYTE> out;
    out.reserve((input.size() * 3) / 4);
    size_t i = 0;
    while (i < input.size())
    {
        int a = B64Index(input[i]); if (a < 0) break; i++;
        int b = (i < input.size()) ? B64Index(input[i]) : -1; if (b >= 0) i++;
        int c = (i < input.size()) ? B64Index(input[i]) : -1; if (c >= 0) i++;
        int d = (i < input.size()) ? B64Index(input[i]) : -1; if (d >= 0) i++;

        unsigned long val = (static_cast<unsigned long>(a) << 18) |
                            (static_cast<unsigned long>(std::max(b,0)) << 12) |
                            (static_cast<unsigned long>(std::max(c,0)) << 6)  |
                             static_cast<unsigned long>(std::max(d,0));
        out.push_back(static_cast<BYTE>((val >> 16) & 0xFF));
        if (c >= 0) out.push_back(static_cast<BYTE>((val >> 8) & 0xFF));
        if (d >= 0) out.push_back(static_cast<BYTE>(val & 0xFF));
    }
    return out;
}

// ============================================================================
// DPAPI encrypt/decrypt
// ============================================================================
static std::vector<BYTE> DPAPIEncrypt(const std::wstring& plain)
{
    DATA_BLOB in, out;
    in.pbData = const_cast<BYTE*>(reinterpret_cast<const BYTE*>(plain.c_str()));
    in.cbData = static_cast<DWORD>(plain.size() * sizeof(wchar_t));

    if (!CryptProtectData(&in, L"AIQuotaMonitor-DeepSeekKey",
                          nullptr, nullptr, nullptr,
                          CRYPTPROTECT_LOCAL_MACHINE | CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};

    std::vector<BYTE> result(out.pbData, out.pbData + out.cbData);
    LocalFree(out.pbData);
    return result;
}

static std::wstring DPAPIDecrypt(const std::vector<BYTE>& cipher)
{
    DATA_BLOB in, out;
    in.pbData = const_cast<BYTE*>(cipher.data());
    in.cbData = static_cast<DWORD>(cipher.size());

    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &out))
        return L"";

    std::wstring result(reinterpret_cast<const wchar_t*>(out.pbData),
                         out.cbData / sizeof(wchar_t));
    LocalFree(out.pbData);
    return result;
}

// ============================================================================
// Public API
// ============================================================================
bool SecureConfigStore::SaveApiKey(int slotIndex, const std::wstring& plainKey,
                                    const std::wstring& configDir)
{
    std::vector<BYTE> cipher = DPAPIEncrypt(plainKey);
    if (cipher.empty()) return false;

    std::string b64 = Base64Encode(cipher);
    std::wstring w64(b64.begin(), b64.end());

    wchar_t keyName[32];
    swprintf(keyName, 32, L"Slot%d", slotIndex);
    WritePrivateProfileStringW(L"SecureKeys", keyName, w64.c_str(), IniPath(configDir).c_str());
    return true;
}

std::wstring SecureConfigStore::LoadApiKey(int slotIndex, const std::wstring& configDir)
{
    wchar_t keyName[32];
    swprintf(keyName, 32, L"Slot%d", slotIndex);
    wchar_t buf[4096] = {};
    GetPrivateProfileStringW(L"SecureKeys", keyName, L"", buf, 4096, IniPath(configDir).c_str());
    if (buf[0] == L'\0') return L"";

    std::string b64(buf, buf + wcslen(buf));
    std::vector<BYTE> cipher = Base64Decode(b64);
    if (cipher.empty()) return L"";

    return DPAPIDecrypt(cipher);
}

void SecureConfigStore::RemoveApiKey(int slotIndex, const std::wstring& configDir)
{
    wchar_t keyName[32];
    swprintf(keyName, 32, L"Slot%d", slotIndex);
    WritePrivateProfileStringW(L"SecureKeys", keyName, nullptr, IniPath(configDir).c_str());
}
