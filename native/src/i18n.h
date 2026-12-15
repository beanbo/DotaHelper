#pragma once

#include <windows.h>
#include <string>
#include <nlohmann/json.hpp>

namespace dh {

using json = nlohmann::json;

enum class Lang : int {
    En = 0,
    Ru = 1,
    ZhCn = 2,
    ZhTw = 3,
};

inline std::string ToLowerAsciiSimple(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return s;
}

inline Lang ParseLang(const std::string& raw) {
    size_t a = 0, b = raw.size();
    while (a < b && (unsigned char)raw[a] <= ' ') a++;
    while (b > a && (unsigned char)raw[b - 1] <= ' ') b--;
    std::string s = ToLowerAsciiSimple(raw.substr(a, b - a));
    for (char& c : s) if (c == '_') c = '-';
    if (s == "ru" || s.rfind("ru-", 0) == 0 || s == "russian") return Lang::Ru;
    if (s == "zh-tw" || s == "zh-hk" || s == "zh-mo" || s == "zh-hant" || s.rfind("zh-hant-", 0) == 0 || s == "tchinese") return Lang::ZhTw;
    if (s == "zh" || s == "zh-cn" || s == "zh-sg" || s == "zh-hans" || s.rfind("zh-hans-", 0) == 0 || s == "schinese" || s.rfind("zh-", 0) == 0) return Lang::ZhCn;
    return Lang::En;
}

inline const char* LangCode(Lang lang) {
    switch (lang) {
        case Lang::Ru: return "ru";
        case Lang::ZhCn: return "zh-CN";
        case Lang::ZhTw: return "zh-TW";
        case Lang::En:
        default: return "en";
    }
}

inline const char* LangSuffix(Lang lang) {
    switch (lang) {
        case Lang::Ru: return "ru";
        case Lang::ZhCn: return "zh_cn";
        case Lang::ZhTw: return "zh_tw";
        case Lang::En:
        default: return "en";
    }
}

inline const wchar_t* LangDWriteLocale(Lang lang) {
    switch (lang) {
        case Lang::Ru: return L"ru-RU";
        case Lang::ZhCn: return L"zh-CN";
        case Lang::ZhTw: return L"zh-TW";
        case Lang::En:
        default: return L"en-US";
    }
}

inline const wchar_t* LangUiFont(Lang lang) {
    switch (lang) {
        case Lang::ZhCn: return L"Microsoft YaHei UI";
        case Lang::ZhTw: return L"Microsoft JhengHei UI";
        case Lang::Ru:
        case Lang::En:
        default: return L"Segoe UI";
    }
}

inline const char* Tr(Lang lang, const char* ru, const char* en, const char* zhCn, const char* zhTw) {
    switch (lang) {
        case Lang::Ru: return ru;
        case Lang::ZhCn: return zhCn;
        case Lang::ZhTw: return zhTw;
        case Lang::En:
        default: return en;
    }
}

inline const char* ModeTitleUtf8(Lang lang) {
    return Tr(lang,
              "DotaHelper — Балаган безумия",
              "DotaHelper — Midway of Madness",
              "DotaHelper — 迷乱奇境",
              "DotaHelper — 瘋狂遊樂園");
}

inline std::string PickLoc(const json& obj, const std::string& baseKey, Lang lang, const std::string& fallback = "") {
    if (!obj.is_object()) return fallback;
    auto tryKey = [&](const std::string& k) -> std::string {
        auto it = obj.find(k);
        if (it != obj.end() && it->is_string()) {
            const auto& v = it->get_ref<const std::string&>();
            if (!v.empty()) return v;
        }
        return {};
    };
    std::string primary = baseKey + "_" + LangSuffix(lang);
    if (auto v = tryKey(primary); !v.empty()) return v;
    if (lang == Lang::ZhTw) {
        if (auto v = tryKey(baseKey + "_zh_cn"); !v.empty()) return v;
    } else if (lang == Lang::ZhCn) {
        if (auto v = tryKey(baseKey + "_zh_tw"); !v.empty()) return v;
    }
    if (auto v = tryKey(baseKey + "_en"); !v.empty()) return v;
    if (auto v = tryKey(baseKey); !v.empty()) return v;
    if (auto v = tryKey(baseKey + "_ru"); !v.empty()) return v;
    return fallback;
}

inline json PickLocArray(const json& obj, const std::string& baseKey, Lang lang) {
    if (!obj.is_object()) return json::array();
    auto tryKey = [&](const std::string& k) -> const json* {
        auto it = obj.find(k);
        if (it != obj.end() && it->is_array() && !it->empty()) return &(*it);
        return nullptr;
    };
    if (auto* a = tryKey(baseKey + "_" + LangSuffix(lang))) return *a;
    if (lang == Lang::ZhTw) {
        if (auto* a = tryKey(baseKey + "_zh_cn")) return *a;
    } else if (lang == Lang::ZhCn) {
        if (auto* a = tryKey(baseKey + "_zh_tw")) return *a;
    }
    if (auto* a = tryKey(baseKey + "_en")) return *a;
    if (auto* a = tryKey(baseKey)) return *a;
    if (auto* a = tryKey(baseKey + "_ru")) return *a;
    return json::array();
}

// For meta_rules.json fields where Russian is stored under bare key ("tag", "role", "label", "reasons")
// and other languages under "<key>_en", "<key>_zh_cn", "<key>_zh_tw".
inline std::string PickRuleStr(const json& obj, const std::string& baseKey, Lang lang, const std::string& fallback = "") {
    if (!obj.is_object()) return fallback;
    auto tryKey = [&](const std::string& k) -> std::string {
        auto it = obj.find(k);
        if (it != obj.end() && it->is_string()) {
            const auto& v = it->get_ref<const std::string&>();
            if (!v.empty()) return v;
        }
        return {};
    };
    if (lang == Lang::Ru) {
        if (auto v = tryKey(baseKey + "_ru"); !v.empty()) return v;
        if (auto v = tryKey(baseKey); !v.empty()) return v;
    } else {
        if (auto v = tryKey(baseKey + "_" + LangSuffix(lang)); !v.empty()) return v;
        if (lang == Lang::ZhTw) {
            if (auto v = tryKey(baseKey + "_zh_cn"); !v.empty()) return v;
        } else if (lang == Lang::ZhCn) {
            if (auto v = tryKey(baseKey + "_zh_tw"); !v.empty()) return v;
        }
    }
    if (auto v = tryKey(baseKey + "_en"); !v.empty()) return v;
    if (auto v = tryKey(baseKey); !v.empty()) return v;
    if (auto v = tryKey(baseKey + "_ru"); !v.empty()) return v;
    return fallback;
}

inline json PickRuleObj(const json& obj, const std::string& baseKey, Lang lang) {
    if (!obj.is_object()) return json::object();
    auto tryKey = [&](const std::string& k) -> const json* {
        auto it = obj.find(k);
        if (it != obj.end() && it->is_object() && !it->empty()) return &(*it);
        return nullptr;
    };
    if (lang == Lang::Ru) {
        if (auto* o = tryKey(baseKey + "_ru")) return *o;
        if (auto* o = tryKey(baseKey)) return *o;
    } else {
        if (auto* o = tryKey(baseKey + "_" + LangSuffix(lang))) return *o;
        if (lang == Lang::ZhTw) {
            if (auto* o = tryKey(baseKey + "_zh_cn")) return *o;
        } else if (lang == Lang::ZhCn) {
            if (auto* o = tryKey(baseKey + "_zh_tw")) return *o;
        }
    }
    if (auto* o = tryKey(baseKey + "_en")) return *o;
    if (auto* o = tryKey(baseKey)) return *o;
    if (auto* o = tryKey(baseKey + "_ru")) return *o;
    return json::object();
}

inline json PickRuleArray(const json& obj, const std::string& baseKey, Lang lang) {
    if (!obj.is_object()) return json::array();
    auto tryKey = [&](const std::string& k) -> const json* {
        auto it = obj.find(k);
        if (it != obj.end() && it->is_array() && !it->empty()) return &(*it);
        return nullptr;
    };
    if (lang == Lang::Ru) {
        if (auto* a = tryKey(baseKey + "_ru")) return *a;
        if (auto* a = tryKey(baseKey)) return *a;
    } else {
        if (auto* a = tryKey(baseKey + "_" + LangSuffix(lang))) return *a;
        if (lang == Lang::ZhTw) {
            if (auto* a = tryKey(baseKey + "_zh_cn")) return *a;
        } else if (lang == Lang::ZhCn) {
            if (auto* a = tryKey(baseKey + "_zh_tw")) return *a;
        }
    }
    if (auto* a = tryKey(baseKey + "_en")) return *a;
    if (auto* a = tryKey(baseKey)) return *a;
    if (auto* a = tryKey(baseKey + "_ru")) return *a;
    return json::array();
}

Lang DetectSystemLang();

}  // namespace dh
