#pragma once

#include "common.h"

struct INetFwRule;

namespace dh {

struct LanAddress {
    std::string label;
    std::string ip;
    std::string url;
    std::string kind;  // "lan" | "local"
};

enum class PhoneRuleMatch { None, Scoped, Legacy };

struct PortStatus {
    int port = 8210;
    bool open = false;
    bool private_profile = false, firewall_allows = false, listening = false;
    bool needs_check = true;
    PhoneRuleMatch rule_match = PhoneRuleMatch::None;
    int bind_error = 0;
    std::string rule_name;
    std::string status_text;
    std::string detail_text;
    std::string error;
};

struct ResourceStats {
    double cpu_pct = 0.0;
    double ram_mb = 0.0;
    int uptime_sec = 0;
};

struct QrMatrix {
    int size = 0;
    std::vector<uint8_t> modules;  // size*size, 1=black, 0=white
    bool at(int x, int y) const { return x >= 0 && y >= 0 && x < size && y < size && modules[(size_t)y * size + x] != 0; }
};

std::vector<LanAddress> DetectLanAddresses(int port, Lang lang = Lang::En);
PortStatus GetPortStatus(int port, Lang lang = Lang::En);
bool ConfigurePrivateFirewallRule(INetFwRule* rule, int port, const std::wstring& exe);
PhoneRuleMatch ClassifyPhoneRule(INetFwRule* rule, int port, const std::wstring& exe);
bool MatchesPrivateFirewallRule(INetFwRule* rule, int port, const std::wstring& exe);
bool InstallPrivateFirewallRule(int port);
PortStatus OpenFirewallPortUac(int port, Lang lang = Lang::En);
bool GetAutostart();
bool SetAutostart(bool enabled);
ResourceStats GetResourceStats();

QrMatrix GenerateQrMatrix(const std::string& text);
std::string GenerateQrSvg(const std::string& text);

// Parse hotkey string like "F8", "Ctrl+Shift+S" into Win32 modifiers + virtual key
bool ParseHotkey(const std::string& spec, UINT& outMods, UINT& outVk);

enum class DotaDisplayMode { Unknown, Borderless, Windowed, ExclusiveFullscreen };
DotaDisplayMode ParseDotaVideoCfg(const std::string& content);
DotaDisplayMode DetectDotaDisplayMode(const std::string& dotaPath = "");

}  // namespace dh
