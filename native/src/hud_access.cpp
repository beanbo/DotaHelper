#include "hud_access.h"
#include <set>

namespace dh {
namespace {
struct FileHandle {
    HANDLE value;
    ~FileHandle() {
        if (value != INVALID_HANDLE_VALUE) CloseHandle(value);
    }
};
std::wstring FinalName(HANDLE h) {
    std::wstring name(32768, L'\0');
    DWORD n = GetFinalPathNameByHandleW(h, name.data(), (DWORD)name.size(), 0);
    if (!n || n >= name.size()) return {};
    name.resize(n);
    return name;
}
}

bool PublicWebFile(const std::string& name) {
    static const std::set<std::string> files = {"index.html", "styles.css", "app.js", "sw.js", "manifest.webmanifest", "icon-192.png", "icon-512.png"};
    return files.contains(name);
}
bool ReadPublishedFile(const std::filesystem::path& root, const std::string& relative, std::vector<uint8_t>& bytes) {
    if (relative.empty() || relative.front() == '/' || relative.find("..") != std::string::npos ||
        relative.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./") != std::string::npos) return false;
    FileHandle dir{CreateFileW(root.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr)};
    if (dir.value == INVALID_HANDLE_VALUE) return false;
    FileHandle file{CreateFileW((root / Utf8ToWide(relative)).c_str(), GENERIC_READ, FILE_SHARE_READ,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE) return false;
    auto base = FinalName(dir.value), resolved = FinalName(file.value);
    if (base.empty() || resolved.empty()) return false;
    base += L'\\';
    if (resolved.size() <= base.size() || CompareStringOrdinal(resolved.c_str(), (int)base.size(), base.c_str(), (int)base.size(), TRUE) != CSTR_EQUAL) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.value, &size) || size.QuadPart < 0 || size.QuadPart > (32 << 20)) return false;
    bytes.resize((size_t)size.QuadPart);
    DWORD actual = 0;
    return ReadFile(file.value, bytes.data(), (DWORD)bytes.size(), &actual, nullptr) && actual == bytes.size();
}
} // namespace dh
