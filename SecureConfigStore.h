#pragma once
#include <string>

// ============================================================================
// SecureConfigStore — encrypt/decrypt DeepSeek API Key with Windows DPAPI.
// The encrypted key is base64-encoded and stored in the plugin's .ini file.
// Plaintext keys only exist as stack variables — never persisted to disk,
// tooltip, log, or UI.
// ============================================================================
class SecureConfigStore
{
public:
    // Save an API key for a given slot (0..7). Encrypts with DPAPI, base64
    // encodes, writes to the plugin ini under [SecureKeys] section.
    bool SaveApiKey(int slotIndex, const std::wstring& plainKey, const std::wstring& configDir);

    // Load and decrypt the API key for a slot. Returns empty string if not found
    // or decryption fails. Caller MUST zero or discard the string after use.
    std::wstring LoadApiKey(int slotIndex, const std::wstring& configDir);

    // Remove a stored key
    void RemoveApiKey(int slotIndex, const std::wstring& configDir);

private:
    static std::wstring IniPath(const std::wstring& configDir);
    static std::string  Base64Encode(const std::vector<BYTE>& data);
    static std::vector<BYTE> Base64Decode(const std::string& input);
};
