// Finds NMRiH 1 maps and the folders holding their textures and models. Only ever reads them.
#pragma once
#include <windows.h>
#include "logic.h"

namespace src {
struct MapFile {
    std::wstring name;
    std::filesystem::path file;
};

struct Library {
    std::vector<MapFile> maps;
    std::vector<std::filesystem::path> content;
};

inline std::vector<std::filesystem::path> SteamCommon() {
    wchar_t p[MAX_PATH]{};
    DWORD n = sizeof p;
    std::vector<std::filesystem::path> out;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, p, &n))
        return out;
    const std::filesystem::path steam = p;
    out.push_back(steam / "steamapps/common");
    try {
        const Bytes b = ReadAll(steam / "steamapps/libraryfolders.vdf");
        const KV kv = ParseKV(Text(b));
        std::function<void(const KV&, int)> go = [&](const KV& k, int d) {
            for (auto& c : k.kids) {
                if (c.key == "path") {
                    std::string v;
                    for (size_t i = 0; i < c.value.size(); ++i) {
                        v += c.value[i];
                        if (c.value[i] == '\\' && i + 1 < c.value.size() && c.value[i + 1] == '\\') ++i;
                    }
                    out.push_back(std::filesystem::path(std::u8string(v.begin(), v.end())) / "steamapps/common");
                }
                if (d < 3) go(c, d + 1);
            }
        };
        go(kv, 0);
    } catch (const std::exception&) {}
    return out;
}

// Folders from which the player opened a map by its full path, so that its name is enough the next time.
inline std::vector<std::filesystem::path> KnownFolders(const std::filesystem::path& own) {
    std::vector<std::filesystem::path> out;
    std::error_code ec;
    if (!std::filesystem::exists(own / "folders.txt", ec)) return out;
    try {
        const Bytes b = ReadAll(own / "folders.txt");
        std::u8string line;
        for (size_t i = 0; i <= b.size(); ++i)
            if (i == b.size() || b[i] == '\n' || b[i] == '\r') {
                if (!line.empty()) out.push_back(std::filesystem::path(line));
                line.clear();
            } else
                line += char8_t(b[i]);
    } catch (const std::exception&) {}
    return out;
}

inline void KnowFolder(const std::filesystem::path& own, const std::filesystem::path& dir) {
    for (auto& d : KnownFolders(own))
        if (_wcsicmp(d.c_str(), dir.c_str()) == 0) return;
    FILE* f = nullptr;
    if (!_wfopen_s(&f, (own / "folders.txt").c_str(), L"ab") && f) {
        const std::u8string t = dir.u8string() + u8"\r\n";
        fwrite(t.data(), 1, t.size(), f);
        fclose(f);
    }
}

inline Library FindLibrary(const std::vector<std::filesystem::path>& commons, const std::filesystem::path& own,
                           const std::vector<std::filesystem::path>& first = {}) {
    Library l;
    std::error_code ec;
    std::set<std::wstring> seen, dirs;
    std::vector<std::filesystem::path> hl2;
    auto maps = [&](const std::filesystem::path& d) {
        for (auto& f : std::filesystem::directory_iterator(d, ec)) {
            std::wstring e = f.path().extension().wstring(), n = f.path().stem().wstring(), k = n;
            for (auto* s : {&e, &k})
                for (auto& c : *s) c = wchar_t(towlower(c));
            if (e == L".bsp" && seen.insert(k).second) l.maps.push_back({n, f.path()});
        }
    };
    auto once = [&](const std::filesystem::path& p) {
        const auto c = std::filesystem::weakly_canonical(p, ec).wstring();
        std::wstring k = c;
        for (auto& x : k) x = wchar_t(towlower(x));
        return std::filesystem::is_directory(p, ec) && dirs.insert(k).second;
    };
    for (auto& d : first) maps(d);
    maps(own);
    for (auto& d : KnownFolders(own)) maps(d);
    if (once(own.parent_path())) l.content.push_back(own.parent_path());
    for (auto* game : {L"nmrih", L"No More Room in Hell", L"No More Room in Hell Dedicated Server"})
        for (auto& c : commons) {
            const auto root = c / game;
            if (!std::filesystem::exists(root / "nmrih/gameinfo.txt", ec) || !once(root / "nmrih")) continue;
            maps(root / "nmrih/maps");
            maps(root / "nmrih/download/maps");
            l.content.push_back(root / "nmrih");
            l.content.push_back(root / "nmrih/download");
            hl2.push_back(root / "hl2");
        }
    for (auto& c : commons)
        if (const auto cs = c / "Counter-Strike Source/cstrike";
            std::filesystem::exists(cs / "gameinfo.txt", ec) && once(cs)) {
            maps(cs / "maps");
            maps(cs / "download/maps");
            l.content.push_back(cs);
            l.content.push_back(cs / "download");
            hl2.push_back(c / "Counter-Strike Source/hl2");
        }
    for (auto& c : commons)
        for (auto& d : std::filesystem::directory_iterator(c.parent_path() / "sourcemods", ec))
            if (std::filesystem::exists(d.path() / "gameinfo.txt", ec) && once(d.path())) {
                maps(d.path() / "maps");
                maps(d.path() / "download/maps");
                l.content.push_back(d.path());
                l.content.push_back(d.path() / "download");
            }
    for (auto& c : commons)
        for (auto& d : std::filesystem::directory_iterator(c.parent_path() / "workshop/content/224260", ec))
            maps(d.path() / "maps");  // Steam Workshop
    // The dedicated server lists the Half-Life 2 textures without having them, so folders that do have them go first.
    for (auto* game :
         {L"Source SDK Base 2013 Multiplayer", L"Counter-Strike Source", L"Half-Life 2", L"Day of Defeat Source"})
        for (auto& c : commons) hl2.push_back(c / game / "hl2");
    std::stable_partition(hl2.begin(), hl2.end(),
                          [&](auto& p) { return std::filesystem::exists(p / "hl2_textures_000.vpk", ec); });
    int full = 0;
    for (auto& p : hl2) {
        const bool has = std::filesystem::exists(p / "hl2_textures_000.vpk", ec);
        if (has && full) continue;
        if (once(p)) {
            l.content.push_back(p);
            full += has;
        }
    }
    std::sort(l.maps.begin(), l.maps.end(),
              [](auto& a, auto& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    return l;
}

// A workshop map brings its own files, in the folder that holds its "maps" folder.
inline void AddOwnFolder(Files& files, const std::filesystem::path& bsp) {
    if (_wcsicmp(bsp.parent_path().filename().c_str(), L"maps") == 0) files.AddFolder(bsp.parent_path().parent_path());
}

// A file that goes with a map: next to it, or packed inside the .bsp.
inline std::optional<Bytes> Companion(const Files& files, const std::filesystem::path& bsp, const char* tail) {
    std::error_code ec;
    const auto name = bsp.stem().u8string();
    const std::string file = std::string(name.begin(), name.end()) + tail;
    const auto beside = bsp.parent_path() / std::u8string(file.begin(), file.end());
    if (std::filesystem::exists(beside, ec)) try {
            return ReadAll(beside);
        } catch (const std::exception&) {}
    if (auto f = files.Read("maps/" + file)) return f;
    return files.Read("mapsno/" + file);  // where some players keep disabled maps
}
}  // namespace src
