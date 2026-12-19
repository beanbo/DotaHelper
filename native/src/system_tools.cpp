#include "system_tools.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netfw.h>
#include <wrl/client.h>
#include <oleauto.h>
#include <psapi.h>
#include <shellapi.h>

#include <algorithm>
#include <sstream>
#include <mutex>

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

namespace {
std::wstring CurrentExe() {
    wchar_t file[32768]{};
    DWORD len = GetModuleFileNameW(nullptr, file, (DWORD)std::size(file));
    return len && len < std::size(file) ? std::wstring(file, len) : std::wstring{};
}
struct BString {
    BSTR value = nullptr;
    BString() = default;
    explicit BString(const std::wstring& text) : value(SysAllocString(text.c_str())) {}
    ~BString() { SysFreeString(value); }
    BString(const BString&) = delete;
};
}
bool InstallPrivateFirewallRule(int port) {
    if (port < 1024 || port > 65535) return false;
    ComGuard com;
    Microsoft::WRL::ComPtr<INetFwPolicy2> policy;
    Microsoft::WRL::ComPtr<INetFwRules> rules;
    Microsoft::WRL::ComPtr<INetFwRule> rule;
    auto exe = CurrentExe();
    if (exe.empty() || FAILED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy))) ||
        FAILED(policy->get_Rules(&rules)) || FAILED(CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&rule)))) return false;
    // Remove any existing or legacy rules sharing the same name so Add() replaces cleanly instead of duplicating.
    BString name(Utf8ToWide(RuleName(port)));
    for (int i = 0; i < 16; ++i) {
        Microsoft::WRL::ComPtr<INetFwRule> existing;
        if (FAILED(rules->Item(name.value, &existing))) break;
        if (FAILED(rules->Remove(name.value))) break;
    }
    return ConfigurePrivateFirewallRule(rule.Get(), port, exe) && SUCCEEDED(rules->Add(rule.Get()));
}

bool ConfigurePrivateFirewallRule(INetFwRule* rule, int port, const std::wstring& exe) {
    BString name(Utf8ToWide(RuleName(port))), app(exe), ports(std::to_wstring(port)), subnet(L"LocalSubnet");
    return SUCCEEDED(rule->put_Name(name.value)) && SUCCEEDED(rule->put_ApplicationName(app.value)) &&
           SUCCEEDED(rule->put_Protocol(NET_FW_IP_PROTOCOL_TCP)) && SUCCEEDED(rule->put_LocalPorts(ports.value)) &&
           SUCCEEDED(rule->put_RemoteAddresses(subnet.value)) && SUCCEEDED(rule->put_Profiles(NET_FW_PROFILE2_PRIVATE)) &&
           SUCCEEDED(rule->put_Direction(NET_FW_RULE_DIR_IN)) && SUCCEEDED(rule->put_Action(NET_FW_ACTION_ALLOW)) &&
           SUCCEEDED(rule->put_Enabled(VARIANT_TRUE));
}
PhoneRuleMatch ClassifyPhoneRule(INetFwRule* rule, int port, const std::wstring& exe) {
    if (!rule) return PhoneRuleMatch::None;
    VARIANT_BOOL en = VARIANT_FALSE;
    NET_FW_RULE_DIRECTION dir = NET_FW_RULE_DIR_OUT;
    NET_FW_ACTION act = NET_FW_ACTION_BLOCK;
    long protocol = 0, profiles = 0;
    BString ports, app, remote, local, remotePorts, service, types;
    if (FAILED(rule->get_Enabled(&en)) || en != VARIANT_TRUE ||
        FAILED(rule->get_Direction(&dir)) || dir != NET_FW_RULE_DIR_IN ||
        FAILED(rule->get_Action(&act)) || act != NET_FW_ACTION_ALLOW ||
        FAILED(rule->get_Protocol(&protocol)) || protocol != NET_FW_IP_PROTOCOL_TCP ||
        FAILED(rule->get_LocalPorts(&ports.value)) || !ports.value || std::to_wstring(port) != ports.value ||
        FAILED(rule->get_Profiles(&profiles)) || !(profiles & NET_FW_PROFILE2_PRIVATE))
        return PhoneRuleMatch::None;
    if (FAILED(rule->get_ApplicationName(&app.value)) || FAILED(rule->get_RemoteAddresses(&remote.value)) || !remote.value ||
        FAILED(rule->get_LocalAddresses(&local.value)) || !local.value || wcscmp(local.value, L"*") != 0 ||
        FAILED(rule->get_RemotePorts(&remotePorts.value)) || !remotePorts.value || wcscmp(remotePorts.value, L"*") != 0 ||
        FAILED(rule->get_ServiceName(&service.value)) || SysStringLen(service.value) != 0 ||
        FAILED(rule->get_InterfaceTypes(&types.value)) || !types.value || _wcsicmp(types.value, L"All") != 0)
        return PhoneRuleMatch::None;
    VARIANT interfaces{};
    const HRESULT hr = rule->get_Interfaces(&interfaces);
    const bool allInterfaces = interfaces.vt == VT_EMPTY || interfaces.vt == VT_NULL ||
        ((interfaces.vt & (VT_ARRAY | VT_BYREF)) == VT_ARRAY && (!interfaces.parray || interfaces.parray->rgsabound[0].cElements == 0));
    VariantClear(&interfaces);
    if (FAILED(hr) || !allInterfaces) return PhoneRuleMatch::None;

    if (profiles == NET_FW_PROFILE2_PRIVATE && app.value && _wcsicmp(app.value, exe.c_str()) == 0 &&
        _wcsicmp(remote.value, L"LocalSubnet") == 0)
        return PhoneRuleMatch::Scoped;
    // Older DotaHelper releases created this port-only rule with netsh.
    if (profiles == (NET_FW_PROFILE2_PRIVATE | NET_FW_PROFILE2_DOMAIN) && !SysStringLen(app.value) &&
        wcscmp(remote.value, L"*") == 0)
        return PhoneRuleMatch::Legacy;
    return PhoneRuleMatch::None;
}

bool MatchesPrivateFirewallRule(INetFwRule* rule, int port, const std::wstring& exe) {
    return ClassifyPhoneRule(rule, port, exe) == PhoneRuleMatch::Scoped;
}

PortStatus GetPortStatus(int port, Lang lang) {
    PortStatus ps;
    ps.port = port;
    ps.rule_name = RuleName(port);
    const auto portText = std::to_string(port);
    ps.status_text = std::string(Tr(lang, "Порт ", "Port ", "端口 ", "連接埠 ")) + portText +
                     Tr(lang, ": доступ не подтверждён", ": access unconfirmed", "：尚未确认访问", "：尚未確認存取");
    ps.detail_text = Tr(lang,
                        "Проверь подключение с телефона или создай правило для частной сети.",
                        "Check from your phone or create a rule for the private network.",
                        "请从手机测试连接，或创建专用网络规则。", "請從手機測試連線，或建立私人網路規則。");

    ComGuard com;
    Microsoft::WRL::ComPtr<INetFwPolicy2> policy;
    if (FAILED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy)))) return ps;
    long profiles = 0;
    if (FAILED(policy->get_CurrentProfileTypes(&profiles))) return ps;
    ps.private_profile = (profiles & NET_FW_PROFILE2_PRIVATE) != 0;
    if (!ps.private_profile) {
        ps.needs_check = false;
        ps.status_text = Tr(lang, "Частная сеть не активна", "No active private network", "专用网络未启用", "私人網路未啟用");
        ps.detail_text = Tr(lang, "Правило для телефона действует в частной сети Windows.", "The phone rule applies to private Windows networks.",
                            "手机规则适用于 Windows 专用网络。", "手機規則適用於 Windows 私人網路。");
        return ps;
    }
    VARIANT_BOOL enabled = VARIANT_TRUE, blockAll = VARIANT_FALSE;
    if (FAILED(policy->get_FirewallEnabled(NET_FW_PROFILE2_PRIVATE, &enabled))) return ps;
    if (enabled == VARIANT_FALSE) {
        ps.detail_text = Tr(lang, "Брандмауэр частной сети выключен.", "The private network firewall is off.",
                            "专用网络防火墙已关闭。", "私人網路防火牆已關閉。");
    } else {
        if (FAILED(policy->get_BlockAllInboundTraffic(NET_FW_PROFILE2_PRIVATE, &blockAll))) return ps;
        if (blockAll == VARIANT_TRUE) {
            ps.needs_check = false;
            ps.status_text = Tr(lang, "Windows блокирует входящие подключения", "Windows blocks inbound connections",
                                "Windows 阻止入站连接", "Windows 封鎖輸入連線");
            ps.detail_text = Tr(lang, "Частный профиль блокирует все входящие подключения, включая исключения.",
                                "The private profile blocks all inbound connections, including exceptions.",
                                "专用配置文件阻止所有入站连接，包括例外规则。", "私人設定檔封鎖所有輸入連線，包括例外規則。");
            return ps;
        }
        Microsoft::WRL::ComPtr<INetFwRules> rules;
        Microsoft::WRL::ComPtr<INetFwRule> rule;
        BString name(Utf8ToWide(ps.rule_name));
        if (FAILED(policy->get_Rules(&rules)) || FAILED(rules->Item(name.value, &rule))) return ps;
        ps.rule_match = ClassifyPhoneRule(rule.Get(), port, CurrentExe());
        if (ps.rule_match == PhoneRuleMatch::None) return ps;
        ps.detail_text = ps.rule_match == PhoneRuleMatch::Legacy
            ? Tr(lang, "Действует правило предыдущей версии DotaHelper для частной и доменной сетей.",
                 "The previous DotaHelper rule allows this port on private and domain networks.",
                 "旧版 DotaHelper 规则允许专用和域网络访问此端口。", "舊版 DotaHelper 規則允許私人及網域網路存取此連接埠。")
            : Tr(lang, "Правило DotaHelper разрешает подключения из домашней подсети.", "The DotaHelper rule allows connections from the local subnet.",
                 "DotaHelper 规则允许本地子网连接。", "DotaHelper 規則允許本機子網路連線。");
    }
    ps.open = ps.firewall_allows = true;
    ps.needs_check = false;
    ps.status_text = std::string(Tr(lang, "Порт ", "Port ", "端口 ", "連接埠 ")) + portText +
                     Tr(lang, " разрешён в частной сети", " allowed on private networks", " 已允许专用网络访问", " 已允許私人網路存取");
    return ps;
}

PortStatus OpenFirewallPortUac(int port, Lang lang) {
    std::wstring exe = CurrentExe();
    std::wstring cmd = L"--install-private-rule " + std::to_wstring(port);
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = cmd.c_str();
    sei.nShow = SW_HIDE;

    if (!ShellExecuteExW(&sei)) {
        DWORD errCode = GetLastError();
        auto st = GetPortStatus(port, lang);
        if (errCode == ERROR_CANCELLED) {
            st.error = Tr(lang,
                          "Запрос прав администратора отменён.",
                          "Administrator permission prompt was cancelled.",
                          "管理员权限请求已取消。",
                          "管理員權限要求已取消。");
        } else {
            st.error = std::string(Tr(lang,
                                      "Не удалось запустить настройку брандмауэра (код ",
                                      "Failed to launch firewall setup (code ",
                                      "无法启动防火墙配置（错误码 ",
                                      "無法啟動防火牆設定（錯誤碼 ")) + std::to_string(errCode) + ")";
        }
        return st;
    }
    DWORD exitCode = 1;
    if (sei.hProcess) {
        if (WaitForSingleObject(sei.hProcess, 15000) == WAIT_OBJECT_0)
            GetExitCodeProcess(sei.hProcess, &exitCode);
        CloseHandle(sei.hProcess);
    }
    auto st = GetPortStatus(port, lang);
    if (exitCode != 0)
        st.error = Tr(lang, "Не удалось применить правило Windows.", "Windows could not apply the rule.",
                      "无法应用 Windows 规则。", "無法套用 Windows 規則。");
    return st;
}

bool GetAutostart() {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    wchar_t buf[1024]{};
    DWORD type = 0;
    DWORD cb = sizeof(buf);
    LSTATUS st = RegQueryValueExW(k, L"DotaHelper", nullptr, &type, (LPBYTE)buf, &cb);
    bool ok = (type == REG_SZ || type == REG_EXPAND_SZ) &&
              ((st == ERROR_SUCCESS && buf[0] != 0) || st == ERROR_MORE_DATA);
    RegCloseKey(k);
    return ok;
}

bool SetAutostart(bool enabled) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return false;
    if (enabled) {
        std::wstring exe = CurrentExe();
        if (exe.empty()) {
            RegCloseKey(k);
            return false;
        }
        std::wstring val = L"\"" + exe + L"\" --minimized";
        RegSetValueExW(k, L"DotaHelper", 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, L"DotaHelper");
    }
    RegCloseKey(k);
    return GetAutostart();
}

ResourceStats GetResourceStats() {
    static std::mutex samples;
    std::lock_guard lock(samples);
    static double prevMono = 0.0;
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

    FILETIME ftCreate{}, ftExit{}, ftKern{}, ftUser{};
    double nowMono = MonotonicSec();
    if (GetProcessTimes(GetCurrentProcess(), &ftCreate, &ftExit, &ftKern, &ftUser)) {
        uint64_t nowProc = ft64(ftKern) + ft64(ftUser);
        if (prevMono > 0.0 && nowMono - prevMono >= 0.2) {  // >= 200ms monotonic delta (immune to NTP jumps)
            double dtWall100ns = (nowMono - prevMono) * 10000000.0;
            double dtProc = (nowProc >= prevProc) ? (double)(nowProc - prevProc) : 0.0;
            lastCpu = std::clamp((dtProc / dtWall100ns) * 100.0 / (double)kNumCpus, 0.0, 100.0);
            prevMono = nowMono;
            prevProc = nowProc;
        } else if (prevMono == 0.0) {
            prevMono = nowMono;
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
        if (tok.empty()) return false;
        if (tok == "ctrl" || tok == "control") outMods |= MOD_CONTROL;
        else if (tok == "alt") outMods |= MOD_ALT;
        else if (tok == "shift") outMods |= MOD_SHIFT;
        else if (tok == "win") outMods |= MOD_WIN;
        else if (outVk)
            return false;
        else if (tok.size() >= 2 && tok[0] == 'f') {
            for (size_t i = 1; i < tok.size(); ++i)
                if (tok[i] < '0' || tok[i] > '9') return false;
            try {
                size_t used = 0;
                int fn = std::stoi(tok.substr(1), &used);
                if (used != tok.size() - 1 || fn < 1 || fn > 24) return false;
                outVk = (UINT)(VK_F1 + fn - 1);
            } catch (...) {
                return false;
            }
        } else if (tok.size() == 1 && ((tok[0] >= 'a' && tok[0] <= 'z') || (tok[0] >= '0' && tok[0] <= '9'))) {
            outVk = (UINT)toupper((unsigned char)tok[0]);
        } else if (tok == "insert") outVk = VK_INSERT;
        else if (tok == "home") outVk = VK_HOME;
        else if (tok == "end") outVk = VK_END;
        else if (tok == "pause") outVk = VK_PAUSE;
        else
            return false;
    }
    if (outVk == 0) return false;
    // Never allow unmodified single alphanumeric keys to hijack global keyboard input.
    if (outMods == 0 && ((outVk >= 'A' && outVk <= 'Z') || (outVk >= '0' && outVk <= '9'))) return false;
    return true;
}

DotaDisplayMode ParseDotaVideoCfg(const std::string& content) {
    int fs = -1, coop = -1, noborder = -1;
    size_t pos = 0;
    while (pos < content.size()) {
        size_t nl = content.find('\n', pos);
        std::string line = content.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = (nl == std::string::npos) ? content.size() : nl + 1;

        size_t q1 = line.find('"');
        if (q1 == std::string::npos) continue;
        size_t q2 = line.find('"', q1 + 1);
        if (q2 == std::string::npos) continue;
        size_t q3 = line.find('"', q2 + 1);
        if (q3 == std::string::npos) continue;
        size_t q4 = line.find('"', q3 + 1);
        if (q4 == std::string::npos) continue;

        std::string key = ToLowerAscii(Trim(line.substr(q1 + 1, q2 - q1 - 1)));
        std::string val = Trim(line.substr(q3 + 1, q4 - q3 - 1));
        int iv = (val == "1" || ToLowerAscii(val) == "true") ? 1
               : ((val == "0" || ToLowerAscii(val) == "false") ? 0 : -1);
        if (iv < 0) continue;

        if (key == "setting.fullscreen") fs = iv;
        else if (key == "setting.coop_fullscreen") coop = iv;
        else if (key == "setting.nowindowborder") noborder = iv;
    }
    if (fs == 1 && coop != 1) return DotaDisplayMode::ExclusiveFullscreen;
    if (coop == 1 || (fs == 0 && noborder == 1)) return DotaDisplayMode::Borderless;
    if (fs == 0) return DotaDisplayMode::Windowed;
    return DotaDisplayMode::Unknown;
}

DotaDisplayMode DetectDotaDisplayMode(const std::string& dotaPath) {
    std::vector<std::filesystem::path> steamRoots;
    auto addRoot = [&](const std::filesystem::path& p) {
        std::error_code ec;
        if (!p.empty() && std::filesystem::exists(p, ec) && !ec) {
            for (const auto& ex : steamRoots) if (ex == p) return;
            steamRoots.push_back(p);
        }
    };

    if (!dotaPath.empty()) {
        std::filesystem::path dp(Utf8ToWide(dotaPath));
        // e.g. C:\Program Files (x86)\Steam\steamapps\common\dota 2 beta -> walk up to Steam root
        if (dp.has_parent_path() && dp.parent_path().has_parent_path() && dp.parent_path().parent_path().has_parent_path()) {
            addRoot(dp.parent_path().parent_path().parent_path());
        }
    }
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[1024]{};
        DWORD cb = sizeof(buf);
        if (RegQueryValueExW(k, L"SteamPath", nullptr, nullptr, (LPBYTE)buf, &cb) == ERROR_SUCCESS && buf[0]) {
            addRoot(std::filesystem::path(buf));
        }
        RegCloseKey(k);
    }
    addRoot(L"C:\\Program Files (x86)\\Steam");

    std::filesystem::path newestFile;
    std::filesystem::file_time_type newestTime{};
    bool hasFile = false;
    auto consider = [&](const std::filesystem::path& f) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(f, ec) || ec) return;
        auto t = std::filesystem::last_write_time(f, ec);
        if (ec) return;
        if (!hasFile || t > newestTime) {
            newestFile = f;
            newestTime = t;
            hasFile = true;
        }
    };

    for (const auto& root : steamRoots) {
        std::error_code ec;
        auto ud = root / L"userdata";
        if (!std::filesystem::is_directory(ud, ec) || ec) continue;
        for (const auto& de : std::filesystem::directory_iterator(ud, ec)) {
            if (ec || !de.is_directory(ec)) continue;
            consider(de.path() / L"570" / L"local" / L"cfg" / L"video.txt");
        }
    }
    if (!dotaPath.empty()) {
        consider(std::filesystem::path(Utf8ToWide(dotaPath)) / L"game" / L"dota" / L"cfg" / L"video.txt");
    }
    if (!hasFile) return DotaDisplayMode::Unknown;

    std::string content;
    if (!ReadFileString(newestFile, content)) return DotaDisplayMode::Unknown;
    return ParseDotaVideoCfg(content);
}

}  // namespace dh
