#include "system_tools.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netfw.h>
#include <oleauto.h>
#include <psapi.h>
#include <shellapi.h>

#include <algorithm>
#include <sstream>

#include "qrcodegen.hpp"

namespace dh {

namespace {
constexpr const wchar_t* kRunRegKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

struct ComGuard {
    bool ok = false;
    ComGuard() { ok = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
    ~ComGuard() { if (ok) CoUninitialize(); }
};

int ScoreAdapter(const std::string& aliasUtf8, uint32_t ipHostOrder) {
    std::string low = ToLowerAscii(aliasUtf8);
    static const char* kSkip[] = {
        "tailscale", "wsl", "default switch", "ovpn", "openvpn", "xray", "v2ray",
        "nekoray", "amnezia", "wireguard", "zerotier", "hamachi", "radmin", "tun", "tap",
        "vmware", "virtualbox", "docker", "isolated", "loopback", "bluetooth", "teredo", "pseudo",
    };
    for (const char* s : kSkip) {
        if (low.find(s) != std::string::npos) return 99;
    }
    uint8_t a = (uint8_t)((ipHostOrder >> 24) & 0xff);
    uint8_t b = (uint8_t)((ipHostOrder >> 16) & 0xff);
    if (a == 127 || (a == 169 && b == 254)) return 99;
    // Exclude Tailscale/CGNAT 100.64.0.0/10 and 198.18.0.0/15
    if (a == 100 && b >= 64 && b <= 127) return 99;
    if (a == 198 && (b == 18 || b == 19)) return 99;

    bool isPriv = (a == 10) || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168);
    if (!isPriv) return 99;
    if (a == 192 && b == 168) return 1;
    if (low.find("wi-fi") != std::string::npos || low.find("wifi") != std::string::npos ||
        low.find("ethernet") != std::string::npos || low.find("lan") != std::string::npos) return 2;
    if (a == 10) return 15;
    return 30;
}

std::string RuleName(int port) {
    return "DotaHelper (TCP " + std::to_string(port) + ")";
}
}  // namespace

std::vector<LanAddress> DetectLanAddresses(int port, Lang lang) {
    struct Cand { int prio; std::string alias; std::string ip; };
    std::vector<Cand> cands;
    std::vector<std::string> seen;

    ULONG bufLen = 32 * 1024;
    std::vector<uint8_t> buf(bufLen);
    ULONG ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                     nullptr, (IP_ADAPTER_ADDRESSES*)buf.data(), &bufLen);
    if (ret == ERROR_BUFFER_OVERFLOW) {
        buf.resize(bufLen);
        ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                   nullptr, (IP_ADAPTER_ADDRESSES*)buf.data(), &bufLen);
    }
    if (ret == NO_ERROR) {
        for (auto* aa = (IP_ADAPTER_ADDRESSES*)buf.data(); aa; aa = aa->Next) {
            if (aa->OperStatus != IfOperStatusUp) continue;
            if (aa->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            std::string alias = aa->FriendlyName ? WideToUtf8(aa->FriendlyName) : "";
            for (auto* ua = aa->FirstUnicastAddress; ua; ua = ua->Next) {
                if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
                auto* sin = (sockaddr_in*)ua->Address.lpSockaddr;
                char ipStr[INET_ADDRSTRLEN]{};
                if (!inet_ntop(AF_INET, &sin->sin_addr, ipStr, sizeof(ipStr))) continue;
                std::string ip(ipStr);
                if (std::find(seen.begin(), seen.end(), ip) != seen.end()) continue;
                seen.push_back(ip);
                uint32_t hostOrder = ntohl(sin->sin_addr.s_addr);
                int prio = ScoreAdapter(alias, hostOrder);
                if (prio < 90) cands.push_back({prio, alias, ip});
            }
        }
    }

    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.prio < b.prio; });
    std::vector<LanAddress> out;
    for (size_t i = 0; i < cands.size() && i < 2; i++) {
        std::string lbl = cands[i].ip.rfind("192.168.", 0) == 0
                              ? std::string(Tr(lang, "Домашняя сеть (Wi-Fi / LAN)", "Home Network (Wi-Fi / LAN)", "家庭网络 (Wi-Fi / LAN)", "家用網路 (Wi-Fi / LAN)"))
                              : (std::string(Tr(lang, "Локальная сеть (", "Local Network (", "局域网 (", "區域網路 (")) + cands[i].alias + ")");
        out.push_back({lbl, cands[i].ip, "http://" + cands[i].ip + ":" + std::to_string(port), "lan"});
    }
    out.push_back({Tr(lang, "Только на этом ПК", "This PC only", "仅本机", "僅限此電腦"), "127.0.0.1", "http://127.0.0.1:" + std::to_string(port), "local"});
    return out;
}

PortStatus GetPortStatus(int port, Lang lang) {
    PortStatus ps;
    ps.port = port;
    ps.rule_name = RuleName(port);
    std::wstring ruleW = Utf8ToWide(ps.rule_name);
    std::string pStr = std::to_string(port);

    ComGuard com;
    INetFwPolicy2* policy = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy))) && policy) {
        VARIANT_BOOL privEnabled = VARIANT_TRUE;
        policy->get_FirewallEnabled(NET_FW_PROFILE2_PRIVATE, &privEnabled);
        if (privEnabled == VARIANT_FALSE) {
            ps.open = true;
            ps.status_text = std::string(Tr(lang, "Порт ", "Port ", "端口 ", "連接埠 ")) + pStr +
                             Tr(lang, " доступен", " is reachable", " 可用", " 可連線");
            ps.detail_text = Tr(lang,
                                "Брандмауэр Windows для частной сети отключён — телефон может подключаться.",
                                "Windows Firewall for Private networks is off — your phone can connect.",
                                "Windows 专用网络防火墙已关闭——手机可以直接连接。",
                                "Windows 私人網路防火牆已關閉——手機可直接連線。");
            policy->Release();
            return ps;
        }

        INetFwRules* rules = nullptr;
        if (SUCCEEDED(policy->get_Rules(&rules)) && rules) {
            BSTR bName = SysAllocString(ruleW.c_str());
            INetFwRule* rule = nullptr;
            if (SUCCEEDED(rules->Item(bName, &rule)) && rule) {
                VARIANT_BOOL en = VARIANT_FALSE;
                NET_FW_RULE_DIRECTION dir = NET_FW_RULE_DIR_OUT;
                NET_FW_ACTION act = NET_FW_ACTION_BLOCK;
                rule->get_Enabled(&en);
                rule->get_Direction(&dir);
                rule->get_Action(&act);
                if (en == VARIANT_TRUE && dir == NET_FW_RULE_DIR_IN && act == NET_FW_ACTION_ALLOW) {
                    ps.open = true;
                    ps.status_text = std::string(Tr(lang, "Порт ", "Port ", "端口 ", "連接埠 ")) + pStr +
                                     Tr(lang, " открыт для телефона", " is open for phone", " 已对手机开放", " 已對手機開放");
                    ps.detail_text = std::string(Tr(lang, "Правило «", "Rule \"", "规则「", "規則「")) + ps.rule_name +
                                     Tr(lang, "» активно в Брандмауэре Windows.", "\" is active in Windows Firewall.", "」已在 Windows 防火墙中生效。", "」已在 Windows 防火牆中啟用。");
                }
                rule->Release();
            }
            SysFreeString(bName);
            rules->Release();
        }
        policy->Release();
    }

    if (!ps.open) {
        ps.status_text = std::string(Tr(lang, "Порт ", "Port ", "端口 ", "連接埠 ")) + pStr +
                         Tr(lang, " закрыт Брандмауэром", " is blocked by Firewall", " 被防火墙拦截", " 遭防火牆封鎖");
        ps.detail_text = Tr(lang,
                            "Нажми «Открыть порт для телефона» — откроем доступ только в домашней сети.",
                            "Click \"Open port for phone\" — allows access on your home network only.",
                            "点击「为手机开放端口」——仅在家庭局域网内放行连接。",
                            "點擊「為手機開放連接埠」——僅於家用區域網路內放行連線。");
    }
    return ps;
}

PortStatus OpenFirewallPortUac(int port, Lang lang) {
    std::string rn = RuleName(port);
    // Fast native netsh command (instant compared to PowerShell!)
    std::wstring cmd =
        L"/c netsh advfirewall firewall delete rule name=\"" + Utf8ToWide(rn) + L"\" >nul 2>&1 & "
        L"netsh advfirewall firewall add rule name=\"" + Utf8ToWide(rn) +
        L"\" dir=in action=allow protocol=TCP localport=" + std::to_wstring(port) + L" profile=private,domain";

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = L"cmd.exe";
    sei.lpParameters = cmd.c_str();
    sei.nShow = SW_HIDE;

    if (!ShellExecuteExW(&sei)) {
        auto st = GetPortStatus(port, lang);
        st.error = Tr(lang,
                      "Запрос прав администратора отменён.",
                      "Administrator permission prompt was cancelled.",
                      "管理员权限请求已取消。",
                      "管理員權限要求已取消。");
        return st;
    }
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 15000);
        CloseHandle(sei.hProcess);
    }
    return GetPortStatus(port, lang);
}

bool GetAutostart() {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    wchar_t buf[1024]{};
    DWORD cb = sizeof(buf);
    bool ok = (RegQueryValueExW(k, L"DotaHelper", nullptr, nullptr, (LPBYTE)buf, &cb) == ERROR_SUCCESS) && buf[0] != 0;
    RegCloseKey(k);
    return ok;
}

bool SetAutostart(bool enabled) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return false;
    if (enabled) {
        wchar_t exe[MAX_PATH * 4]{};
        GetModuleFileNameW(nullptr, exe, (DWORD)std::size(exe));
        std::wstring val = std::wstring(L"\"") + exe + L"\" --minimized";
        RegSetValueExW(k, L"DotaHelper", 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, L"DotaHelper");
    }
    RegCloseKey(k);
    return GetAutostart();
}

ResourceStats GetResourceStats() {
    static uint64_t prevWall = 0;
    static uint64_t prevProc = 0;
    static double lastCpu = 0.0;
    static const DWORD kNumCpus = []() {
        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        return std::max<DWORD>(1, si.dwNumberOfProcessors);
    }();
    static const double kBootSec = MonotonicSec();

    auto ft64 = [](const FILETIME& ft) -> uint64_t {
        return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    };

    FILETIME ftCreate{}, ftExit{}, ftKern{}, ftUser{}, ftNow{};
    GetSystemTimeAsFileTime(&ftNow);
    if (GetProcessTimes(GetCurrentProcess(), &ftCreate, &ftExit, &ftKern, &ftUser)) {
        uint64_t nowWall = ft64(ftNow);
        uint64_t nowProc = ft64(ftKern) + ft64(ftUser);
        if (prevWall > 0 && nowWall > prevWall + 2000000) {  // >= 200ms delta
            double dtWall = (double)(nowWall - prevWall);
            double dtProc = (double)(nowProc - prevProc);
            lastCpu = std::clamp((dtProc / dtWall) * 100.0 / (double)kNumCpus, 0.0, 100.0);
            prevWall = nowWall;
            prevProc = nowProc;
        } else if (prevWall == 0) {
            prevWall = nowWall;
            prevProc = nowProc;
        }
    }

    PROCESS_MEMORY_COUNTERS_EX pmc{};
    double ramMb = 0.0;
    if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof(pmc))) {
        ramMb = (double)pmc.WorkingSetSize / (1024.0 * 1024.0);
    }
    return {std::round(lastCpu * 10.0) / 10.0, std::round(ramMb * 10.0) / 10.0, (int)(MonotonicSec() - kBootSec)};
}

QrMatrix GenerateQrMatrix(const std::string& text) {
    QrMatrix out;
    if (text.empty()) return out;
    try {
        auto qr = qrcodegen::QrCode::encodeText(text.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
        out.size = qr.getSize();
        out.modules.resize((size_t)out.size * out.size);
        for (int y = 0; y < out.size; y++) {
            for (int x = 0; x < out.size; x++) {
                out.modules[(size_t)y * out.size + x] = qr.getModule(x, y) ? 1 : 0;
            }
        }
    } catch (...) {}
    return out;
}

std::string GenerateQrSvg(const std::string& text) {
    auto qr = GenerateQrMatrix(text);
    if (qr.size <= 0) return "<svg xmlns=\"http://www.w3.org/2000/svg\"/>";
    const int border = 2;
    const int vb = qr.size + border * 2;
    std::ostringstream ss;
    ss << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
       << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " << vb << " " << vb << "\" shape-rendering=\"crispEdges\">"
       << "<rect width=\"100%\" height=\"100%\" fill=\"#ffffff\"/>"
       << "<path d=\"";
    for (int y = 0; y < qr.size; y++) {
        for (int x = 0; x < qr.size; x++) {
            if (qr.at(x, y)) {
                ss << "M" << (x + border) << "," << (y + border) << "h1v1h-1z";
            }
        }
    }
    ss << "\" fill=\"#000000\"/></svg>";
    return ss.str();
}

bool ParseHotkey(const std::string& spec, UINT& outMods, UINT& outVk) {
    outMods = 0;
    outVk = 0;
    std::string s = Trim(spec);
    if (s.empty()) return false;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t plus = s.find('+', pos);
        std::string tok = ToLowerAscii(Trim(s.substr(pos, plus == std::string::npos ? std::string::npos : plus - pos)));
        pos = (plus == std::string::npos) ? (s.size() + 1) : (plus + 1);
        if (tok.empty()) continue;
        if (tok == "ctrl" || tok == "control") outMods |= MOD_CONTROL;
        else if (tok == "alt") outMods |= MOD_ALT;
        else if (tok == "shift") outMods |= MOD_SHIFT;
        else if (tok == "win") outMods |= MOD_WIN;
        else if (tok.size() >= 2 && tok[0] == 'f') {
            try {
                int fn = std::stoi(tok.substr(1));
                if (fn >= 1 && fn <= 24) outVk = (UINT)(VK_F1 + fn - 1);
            } catch (...) {}
        } else if (tok.size() == 1 && ((tok[0] >= 'a' && tok[0] <= 'z') || (tok[0] >= '0' && tok[0] <= '9'))) {
            outVk = (UINT)toupper((unsigned char)tok[0]);
        } else if (tok == "insert") outVk = VK_INSERT;
        else if (tok == "home") outVk = VK_HOME;
        else if (tok == "end") outVk = VK_END;
        else if (tok == "pause") outVk = VK_PAUSE;
    }
    return outVk != 0;
}

}  // namespace dh
