#pragma once

#include "common.h"

namespace dh {

struct LanAddress {
    std::string label;
    std::string ip;
    std::string url;
    std::string kind;  // "lan" | "local"
};

struct PortStatus {
    int port = 8210;
    bool open = false;
    std::string rule_name;
    std::string status_ru;
    std::string detail_ru;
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

std::vector<LanAddress> DetectLanAddresses(int port);
PortStatus GetPortStatus(int port);
PortStatus OpenFirewallPortUac(int port);
bool GetAutostart();
bool SetAutostart(bool enabled);
ResourceStats GetResourceStats();

QrMatrix GenerateQrMatrix(const std::string& text);
std::string GenerateQrSvg(const std::string& text);

// Parse hotkey string like "F8", "Ctrl+Shift+S" into Win32 modifiers + virtual key
bool ParseHotkey(const std::string& spec, UINT& outMods, UINT& outVk);

}  // namespace dh
