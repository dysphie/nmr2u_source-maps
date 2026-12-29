// Readers for Source engine files: LZMA, VPK, zip (inside maps), KeyValues, VTF and VMT. No engine calls. Treat all
// input as untrusted.
#pragma once
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace src {
using Bytes = std::vector<uint8_t>;

struct Error : std::runtime_error {
    using runtime_error::runtime_error;
};

// Bounds-checked view: reading past the end throws.
struct View {
    const uint8_t* p = nullptr;
    size_t n = 0;
    View() = default;

    View(const uint8_t* d, size_t s) : p(d), n(s) {}

    View(const Bytes& b) : p(b.data()), n(b.size()) {}

    template <class T>
    T at(size_t o) const {
        if (o > n || n - o < sizeof(T)) throw Error("file is damaged");
        T v;
        memcpy(&v, p + o, sizeof v);
        return v;
    }

    View sub(size_t o, size_t s) const {
        if (o > n || n - o < s) throw Error("file is damaged");
        return {p + o, s};
    }

    std::string str(size_t o, size_t max = 512) const {
        std::string s;
        while (s.size() < max && at<char>(o)) s += at<char>(o++);
        return s;
    }
};

template <class T>
std::vector<T> Array(View v) {
    std::vector<T> a(v.n / sizeof(T));
    if (!a.empty()) memcpy(a.data(), v.p, a.size() * sizeof(T));
    return a;
}

inline std::string Low(std::string s) {
    for (auto& c : s) c = c == '\\' ? '/' : char(tolower(uint8_t(c)));
    s.erase(std::unique(s.begin(), s.end(), [](char a, char b) { return a == '/' && b == '/'; }), s.end());
    return s;
}

// ---- LZMA ----------------------------------------------------------------------------------------
inline Bytes Lzma(const uint8_t* props, View in, size_t size) {
    if (size > (512u << 20) || in.n < 5) throw Error("bad compressed data");
    int d = props[0];
    if (d >= 225) throw Error("bad compressed data");
    const int lc = d % 9;
    d /= 9;
    const int lp = d % 5, pb = d / 5;
    std::vector<uint16_t> lit(size_t(0x300) << (lc + lp), 1024);

    struct Len {
        uint16_t c1 = 1024, c2 = 1024, low[16][8], mid[16][8], high[256];

        Len() {
            std::fill_n(&low[0][0], 128, uint16_t(1024));
            std::fill_n(&mid[0][0], 128, uint16_t(1024));
            std::fill_n(high, 256, uint16_t(1024));
        }
    } len, rep;

    uint16_t isMatch[12][16], isRep[12], g0[12], g1[12], g2[12], rep0Long[12][16], slot[4][64], spec[128], align[16];
    for (auto [a, n] : {std::pair{&isMatch[0][0], 192},
                        {isRep, 12},
                        {g0, 12},
                        {g1, 12},
                        {g2, 12},
                        {&rep0Long[0][0], 192},
                        {&slot[0][0], 256},
                        {spec, 128},
                        {align, 16}})
        std::fill_n(a, n, uint16_t(1024));
    size_t ip = 1;
    uint32_t range = 0xffffffff, code = 0;
    auto next = [&]() -> uint8_t { return ip < in.n ? in.p[ip++] : (++ip, uint8_t(0)); };
    for (int i = 0; i < 4; ++i) code = code << 8 | next();
    auto norm = [&] {
        if (range < (1u << 24)) {
            range <<= 8;
            code = code << 8 | next();
        }
    };
    auto bit = [&](uint16_t& p) -> int {
        norm();
        const uint32_t b = (range >> 11) * p;
        if (code < b) {
            range = b;
            p += (2048 - p) >> 5;
            return 0;
        }
        range -= b;
        code -= b;
        p -= p >> 5;
        return 1;
    };
    auto tree = [&](uint16_t* p, int bits) {
        int m = 1;
        for (int i = 0; i < bits; ++i) m = m * 2 + bit(p[m]);
        return m - (1 << bits);
    };
    auto rtree = [&](uint16_t* p, int bits) {
        int m = 1, s = 0;
        for (int i = 0; i < bits; ++i) {
            const int b = bit(p[m]);
            m = m * 2 + b;
            s |= b << i;
        }
        return s;
    };
    auto length = [&](Len& l, int ps) {
        if (!bit(l.c1)) return tree(l.low[ps], 3);
        if (!bit(l.c2)) return 8 + tree(l.mid[ps], 3);
        return 16 + tree(l.high, 8);
    };
    Bytes out;
    out.reserve(size);
    uint32_t r0 = 0, r1 = 0, r2 = 0, r3 = 0;
    int st = 0;
    while (out.size() < size) {
        if (ip > in.n + 8) throw Error("bad compressed data");
        const int ps = int(out.size()) & ((1 << pb) - 1);
        if (!bit(isMatch[st][ps])) {
            const uint8_t prev = out.empty() ? 0 : out.back();
            uint16_t* p = &lit[size_t(0x300) * (((out.size() & ((1u << lp) - 1)) << lc) + (prev >> (8 - lc)))];
            int s = 1;
            if (st >= 7) {
                if (r0 >= out.size()) throw Error("bad compressed data");
                int m = out[out.size() - r0 - 1];
                while (s < 0x100) {
                    const int mb = m >> 7 & 1;
                    m <<= 1;
                    const int b = bit(p[((1 + mb) << 8) + s]);
                    s = s * 2 | b;
                    if (mb != b) break;
                }
            }
            while (s < 0x100) s = s * 2 | bit(p[s]);
            out.push_back(uint8_t(s));
            st = st < 4 ? 0 : st < 10 ? st - 3 : st - 6;
            continue;
        }
        int l;
        if (bit(isRep[st])) {
            if (out.empty()) throw Error("bad compressed data");
            if (!bit(g0[st])) {
                if (!bit(rep0Long[st][ps])) {
                    st = st < 7 ? 9 : 11;
                    if (r0 >= out.size()) throw Error("bad compressed data");
                    out.push_back(out[out.size() - r0 - 1]);
                    continue;
                }
            } else {
                uint32_t t;
                if (!bit(g1[st]))
                    t = r1;
                else {
                    if (!bit(g2[st]))
                        t = r2;
                    else {
                        t = r3;
                        r3 = r2;
                    }
                    r2 = r1;
                }
                r1 = r0;
                r0 = t;
            }
            l = length(rep, ps);
            st = st < 7 ? 8 : 11;
        } else {
            r3 = r2;
            r2 = r1;
            r1 = r0;
            l = length(len, ps);
            st = st < 7 ? 7 : 10;
            const int sl = tree(slot[std::min(l, 3)], 6);
            if (sl < 4)
                r0 = sl;
            else {
                const int nb = (sl >> 1) - 1;
                r0 = uint32_t(2 | (sl & 1)) << nb;
                if (sl < 14)
                    r0 += rtree(spec + r0 - sl, nb);
                else {
                    uint32_t v = 0;
                    for (int i = 0; i < nb - 4; ++i) {
                        norm();
                        range >>= 1;
                        const uint32_t t = 0u - ((code - range) >> 31);
                        code -= range & ~t;
                        v = v * 2 + (t + 1);
                    }
                    r0 += v << 4;
                    r0 += rtree(align, 4);
                }
            }
            if (r0 == 0xffffffff) break;
        }
        if (r0 >= out.size()) throw Error("bad compressed data");
        for (l += 2; l-- && out.size() < size;) out.push_back(out[out.size() - r0 - 1]);
    }
    if (out.size() != size) throw Error("bad compressed data");
    return out;
}

// A lump, unpacked if it starts with Valve's LZMA header.
inline Bytes Unpack(View v) {
    if (v.n < 17 || memcmp(v.p, "LZMA", 4)) return Bytes(v.p, v.p + v.n);
    return Lzma(v.p + 12, v.sub(17, std::min<size_t>(v.at<uint32_t>(8), v.n - 17)), v.at<uint32_t>(4));
}

// ---- files ---------------------------------------------------------------------------------------
inline Bytes ReadAll(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) throw Error("file not found");
    Bytes b(size_t(f.tellg()));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(b.data()), std::streamsize(b.size()));
    return b;
}

// Game files by path such as "materials/x.vmt": first the map's own, then loose folders, then VPK archives.
class Files {
public:
    void AddZip(Bytes zip) {
        zip_ = std::move(zip);
        const View z(zip_);
        if (z.n < 22) return;
        size_t e = z.n - 22;
        while (e && z.at<uint32_t>(e) != 0x06054b50) --e;
        if (z.at<uint32_t>(e) != 0x06054b50) return;
        size_t o = z.at<uint32_t>(e + 16);
        for (int i = z.at<uint16_t>(e + 10); i-- && o + 46 <= z.n && z.at<uint32_t>(o) == 0x02014b50;) {
            const size_t nl = z.at<uint16_t>(o + 28);
            const auto nm = z.sub(o + 46, nl);
            inZip_[Low({reinterpret_cast<const char*>(nm.p), nl})] = o;
            o += 46 + nl + z.at<uint16_t>(o + 30) + z.at<uint16_t>(o + 32);
        }
    }

    void AddFolder(const std::filesystem::path& dir) {
        folders_.push_back(dir);
        std::error_code ec;
        for (auto& f : std::filesystem::directory_iterator(dir, ec)) {
            const auto u = f.path().filename().u8string();
            const auto n = Low(std::string(u.begin(), u.end()));
            if (n.ends_with("_dir.vpk") && (n.find("sound") == n.npos || n.find("sound_misc") != n.npos)) try {
                    AddVpk(f.path());
                } catch (const std::exception&) {}
        }
    }

    std::optional<Bytes> Read(const std::string& name) const {
        const std::string n = Low(name);
        try {
            if (const auto i = inZip_.find(n); i != inZip_.end()) return Unzip(i->second);
            if (n.find("..") == n.npos && n.find(':') == n.npos)
                for (auto& d : folders_) {
                    std::error_code ec;
                    const auto p = d / n;
                    if (std::filesystem::is_regular_file(p, ec)) return ReadAll(p);
                }
            if (const auto i = inVpk_.find(n); i != inVpk_.end()) {
                const Entry& e = i->second;
                const auto& dir = vpks_[e.vpk];
                Bytes b = e.pre;
                if (!e.len) return b;
                std::wstring p = dir.path.wstring();
                uint64_t off = e.off;
                if (e.archive == 0x7fff)
                    off += dir.data;
                else {
                    wchar_t num[16];
                    swprintf(num, 16, L"_%03d.vpk", e.archive);
                    p = p.substr(0, p.size() - 8) + num;
                }
                std::ifstream f(p, std::ios::binary);
                if (!f || e.len > (256u << 20)) return {};
                const size_t at = b.size();
                b.resize(at + e.len);
                f.seekg(std::streamoff(off));
                f.read(reinterpret_cast<char*>(b.data() + at), e.len);
                if (!f) return {};
                return b;
            }
        } catch (const std::exception&) {}
        return {};
    }

    // First file whose name (without folder) matches, for example "w_tool_welder.mdl".
    std::string Find(const std::string& file) const {
        const auto i = byName_.find(Low(file));
        return i == byName_.end() ? "" : i->second;
    }

    bool Empty() const { return inVpk_.empty(); }

private:
    struct Entry {
        int vpk, archive;
        uint32_t off, len;
        Bytes pre;
    };

    struct Vpk {
        std::filesystem::path path;
        uint64_t data;
    };

    void AddVpk(const std::filesystem::path& path) {
        const Bytes b = ReadAll(path);
        const View v(b);
        if (v.at<uint32_t>(0) != 0x55aa1234) return;
        size_t o = v.at<uint32_t>(4) == 1 ? 12 : 28;
        vpks_.push_back({path, o + v.at<uint32_t>(8)});
        const int id = int(vpks_.size()) - 1;
        auto s = [&] {
            std::string r = v.str(o, 1024);
            o += r.size() + 1;
            return r;
        };
        for (std::string ext; !(ext = s()).empty();)
            for (std::string dir; !(dir = s()).empty();)
                for (std::string nm; !(nm = s()).empty();) {
                    const uint16_t pre = v.at<uint16_t>(o + 4);
                    const View pv = v.sub(o + 18, pre);
                    const std::string file = nm + "." + ext, full = Low(dir == " " ? file : dir + "/" + file);
                    inVpk_.try_emplace(full, Entry{id, v.at<uint16_t>(o + 6), v.at<uint32_t>(o + 8),
                                                   v.at<uint32_t>(o + 12), Bytes(pv.p, pv.p + pv.n)});
                    if (ext == "mdl") byName_.try_emplace(Low(file), full);
                    o += 18 + pre;
                }
    }

    Bytes Unzip(size_t dir) const {
        const View z(zip_);
        const int method = z.at<uint16_t>(dir + 10);
        const size_t packed = z.at<uint32_t>(dir + 20), size = z.at<uint32_t>(dir + 24),
                     local = z.at<uint32_t>(dir + 42);
        const View d = z.sub(local + 30 + z.at<uint16_t>(local + 26) + z.at<uint16_t>(local + 28), packed);
        if (method == 0) return Bytes(d.p, d.p + d.n);
        if (method == 14) {
            const size_t pl = d.at<uint16_t>(2);
            if (pl < 5) throw Error("bad zip");
            return Lzma(d.sub(4, 5).p, d.sub(4 + pl, d.n - 4 - pl), size);
        }
        throw Error("unsupported zip");
    }

    Bytes zip_;
    std::unordered_map<std::string, size_t> inZip_;
    std::vector<std::filesystem::path> folders_;
    std::vector<Vpk> vpks_;
    std::unordered_map<std::string, Entry> inVpk_;
    std::unordered_map<std::string, std::string> byName_;
};

// ---- KeyValues -----------------------------------------------------------------------------------
struct KV {
    std::string key, value;
    std::vector<KV> kids;

    const KV* Find(const char* k) const {
        for (auto& c : kids)
            if (c.key == k) return &c;
        return nullptr;
    }

    std::string Get(const char* k, const char* d = "") const {
        const KV* c = Find(k);
        return c ? c->value : d;
    }
};

inline KV ParseKV(const std::string& t) {
    size_t i = 0;
    int depth = 0;
    auto token = [&](bool& quoted) -> std::string {
        for (;; ++i) {
            if (i >= t.size()) return "";
            if (t[i] == '/' && i + 1 < t.size() && t[i + 1] == '/') {
                while (i < t.size() && t[i] != '\n') ++i;
                if (i >= t.size()) return "";
            }
            if (uint8_t(t[i]) > ' ') break;
        }
        quoted = t[i] == '"';
        if (quoted) {
            const size_t s = ++i;
            while (i < t.size() && t[i] != '"') ++i;
            std::string r = t.substr(s, i - s);
            if (i < t.size()) ++i;
            return r;
        }
        if (t[i] == '{' || t[i] == '}') return std::string(1, t[i++]);
        const size_t s = i;
        while (i < t.size() && uint8_t(t[i]) > ' ' && t[i] != '{' && t[i] != '}' && t[i] != '"') ++i;
        return t.substr(s, i - s);
    };
    auto block = [&](auto&& self, KV& into) -> void {
        if (depth >= 32) return;
        ++depth;
        for (;;) {
            bool q = false;
            std::string k = token(q);
            if ((k.empty() && !q) || (k == "}" && !q)) break;
            if (k == "{" && !q) continue;
            KV c;
            c.key = Low(k);
            bool vq = false;
            const size_t back = i;
            const std::string v = token(vq);
            if (v == "{" && !vq)
                self(self, c);
            else if (v == "}" && !vq)
                i = back;
            else
                c.value = v;
            into.kids.push_back(std::move(c));
        }
        --depth;
    };
    KV root;
    block(block, root);
    return root;
}

inline std::string Text(const Bytes& b) {  // UTF-16 or 8-bit text to UTF-8
    if (b.size() > 1 && b[0] == 0xff && b[1] == 0xfe) {
        const auto* w = reinterpret_cast<const wchar_t*>(b.data() + 2);
        const int n = int(b.size() / 2 - 1);
        std::string s(WideCharToMultiByte(CP_UTF8, 0, w, n, nullptr, 0, nullptr, nullptr), 0);
        WideCharToMultiByte(CP_UTF8, 0, w, n, s.data(), int(s.size()), nullptr, nullptr);
        return s;
    }
    return std::string(b.begin(), b.end());
}

inline bool Numbers(const std::string& s, float* out, int n) {
    const char* p = s.c_str();
    while (*p == '[' || *p == '{' || *p == ' ') ++p;
    for (int i = 0; i < n; ++i) {
        char* e;
        out[i] = strtof(p, &e);
        if (e == p || !std::isfinite(out[i])) return false;
        p = e;
    }
    return true;
}

// ---- textures ------------------------------------------------------------------------------------
enum Format { BGRA8 = 2, DXT1 = 5, DXT3 = 6, DXT5 = 7 };  // Unreal's EPixelFormat

struct Texture {
    int w = 0, h = 0;
    Format format = DXT1;
    std::vector<Bytes> mips;
};  // largest first

inline size_t MipSize(Format f, int w, int h) {
    return f == BGRA8 ? size_t(w) * h * 4 : size_t((w + 3) / 4) * ((h + 3) / 4) * (f == DXT1 ? 8 : 16);
}

inline std::optional<Texture> LoadVtf(const Bytes& b, int maxSize) {
    try {
        const View v(b);
        if (v.at<uint32_t>(0) != 0x00465456) return {};
        const uint32_t minor = v.at<uint32_t>(8), header = v.at<uint32_t>(12), flags = v.at<uint32_t>(20);
        const int w = v.at<uint16_t>(16), h = v.at<uint16_t>(18), frames = std::max<int>(1, v.at<uint16_t>(24)),
                  fmt = v.at<int32_t>(52), mips = v.at<uint8_t>(56);
        if (!w || !h || w > 8192 || h > 8192 || !mips || mips > 14) return {};
        const int faces = flags & 0x4000 ? 6 : 1;
        int bytes = 0;
        Format f = BGRA8;
        switch (fmt) {
            case 13:
            case 20:
                f = DXT1;
                break;
            case 14:
                f = DXT3;
                break;
            case 15:
                f = DXT5;
                break;
            case 0:
            case 1:
            case 11:
            case 12:
            case 16:
                bytes = 4;
                break;
            case 2:
            case 3:
            case 9:
            case 10:
                bytes = 3;
                break;
            case 4:
            case 17:
            case 18:
            case 19:
            case 21:
            case 6:
                bytes = 2;
                break;
            case 5:
            case 8:
                bytes = 1;
                break;
            default:
                return {};
        }
        auto size = [&](int m) {
            const int x = std::max(1, w >> m), y = std::max(1, h >> m);
            return bytes ? size_t(x) * y * bytes : MipSize(f, x, y);
        };
        size_t o =
            header +
            (v.at<int32_t>(57) == 13 && v.at<uint8_t>(61) ? MipSize(DXT1, v.at<uint8_t>(61), v.at<uint8_t>(62)) : 0);
        if (minor >= 3)
            for (uint32_t i = 0, n = std::min(32u, v.at<uint32_t>(68)); i < n; ++i)
                if ((v.at<uint32_t>(80 + 8 * i) & 0xffffff) == 0x30) o = v.at<uint32_t>(84 + 8 * i);
        Texture t;
        t.format = f;
        std::vector<size_t> at(mips);
        for (int m = mips; m--;) {
            at[m] = o;
            o += size(m) * frames * faces;
        }
        for (int m = 0; m < mips; ++m) {
            const int x = std::max(1, w >> m), y = std::max(1, h >> m);
            if ((x > maxSize || y > maxSize) && m + 1 < mips) continue;
            if (!t.mips.empty() && !bytes && (x < 4 || y < 4)) break;
            const View d = v.sub(at[m], size(m));
            if (t.mips.empty()) t.w = x, t.h = y;
            if (!bytes) {
                t.mips.emplace_back(d.p, d.p + d.n);
                continue;
            }
            Bytes px(size_t(x) * y * 4);
            for (size_t i = 0; i < size_t(x) * y; ++i) {
                const uint8_t* s = d.p + i * bytes;
                uint8_t* q = &px[i * 4];
                auto set = [&](int r, int g, int bl, int a) {
                    q[0] = uint8_t(bl);
                    q[1] = uint8_t(g);
                    q[2] = uint8_t(r);
                    q[3] = uint8_t(a);
                };
                const uint16_t s16 = bytes == 2 ? uint16_t(s[0] | s[1] << 8) : 0;
                switch (fmt) {
                    case 0:
                        set(s[0], s[1], s[2], s[3]);
                        break;
                    case 1:
                        set(s[3], s[2], s[1], s[0]);
                        break;
                    case 11:
                        set(s[1], s[2], s[3], s[0]);
                        break;
                    case 12:
                        set(s[2], s[1], s[0], s[3]);
                        break;
                    case 16:
                        set(s[2], s[1], s[0], 255);
                        break;
                    case 2:
                    case 9:
                        set(s[0], s[1], s[2], 255);
                        break;
                    case 3:
                    case 10:
                        set(s[2], s[1], s[0], 255);
                        break;
                    case 5:
                        set(s[0], s[0], s[0], 255);
                        break;
                    case 8:
                        set(255, 255, 255, s[0]);
                        break;
                    case 6:
                        set(s[0], s[0], s[0], s[1]);
                        break;
                    case 19:
                        set((s16 >> 8 & 15) * 17, (s16 >> 4 & 15) * 17, (s16 & 15) * 17, (s16 >> 12) * 17);
                        break;
                    case 18:
                    case 21:
                        set((s16 >> 10 & 31) * 255 / 31, (s16 >> 5 & 31) * 255 / 31, (s16 & 31) * 255 / 31,
                            fmt == 21 ? (s16 >> 15) * 255 : 255);
                        break;
                    case 4:
                        set((s16 & 31) * 255 / 31, (s16 >> 5 & 63) * 255 / 63, (s16 >> 11) * 255 / 31, 255);
                        break;
                    default:
                        set((s16 >> 11) * 255 / 31, (s16 >> 5 & 63) * 255 / 63, (s16 & 31) * 255 / 31, 255);
                }
            }
            t.mips.push_back(std::move(px));
        }
        // Block-compressed textures must start on whole blocks.
        if (t.mips.empty() || (f != BGRA8 && (t.w % 4 || t.h % 4))) return {};
        return t;
    } catch (const std::exception&) {
        return {};
    }
}

// One mip as RGBA pixels.
struct Pixels {
    int w = 0, h = 0;
    std::vector<uint32_t> px;
};  // 0xAABBGGRR

inline Pixels Decode(const Texture& t, int mip) {
    mip = std::clamp(mip, 0, int(t.mips.size()) - 1);
    Pixels o{std::max(1, t.w >> mip), std::max(1, t.h >> mip), {}};
    o.px.resize(size_t(o.w) * o.h);
    const Bytes& d = t.mips[mip];
    if (t.format == BGRA8) {
        for (size_t i = 0; i < o.px.size(); ++i)
            o.px[i] = d[i * 4 + 2] | d[i * 4 + 1] << 8 | d[i * 4] << 16 | uint32_t(d[i * 4 + 3]) << 24;
        return o;
    }
    const int bs = t.format == DXT1 ? 8 : 16;
    size_t at = 0;
    for (int by = 0; by < o.h; by += 4)
        for (int bx = 0; bx < o.w; bx += 4, at += bs) {
            const uint8_t* b = &d[at];
            const uint8_t* c = b + bs - 8;
            const int c0 = c[0] | c[1] << 8, c1 = c[2] | c[3] << 8;
            int r[4], g[4], bl[4], a[4] = {255, 255, 255, 255};
            r[0] = (c0 >> 11) * 255 / 31;
            g[0] = (c0 >> 5 & 63) * 255 / 63;
            bl[0] = (c0 & 31) * 255 / 31;
            r[1] = (c1 >> 11) * 255 / 31;
            g[1] = (c1 >> 5 & 63) * 255 / 63;
            bl[1] = (c1 & 31) * 255 / 31;
            const bool four = c0 > c1 || bs == 16;
            for (int* k : {r, g, bl}) {
                k[2] = four ? (2 * k[0] + k[1]) / 3 : (k[0] + k[1]) / 2;
                k[3] = four ? (k[0] + 2 * k[1]) / 3 : 0;
            }
            if (!four) a[3] = 0;
            int al[8]{};
            if (t.format == DXT5) {
                al[0] = b[0];
                al[1] = b[1];
                for (int i = 2; i < 8; ++i)
                    al[i] = b[0] > b[1] ? ((8 - i) * b[0] + (i - 1) * b[1]) / 7
                            : i < 6     ? ((6 - i) * b[0] + (i - 1) * b[1]) / 5
                            : i == 6    ? 0
                                        : 255;
            }
            uint64_t ab = 0;
            if (bs == 16) memcpy(&ab, b + (t.format == DXT5 ? 2 : 0), t.format == DXT5 ? 6 : 8);
            uint32_t ix;
            memcpy(&ix, c + 4, 4);
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x) {
                    const int i = y * 4 + x, k = ix >> (2 * i) & 3;
                    if (bx + x >= o.w || by + y >= o.h) continue;
                    const int alpha = bs == 8            ? a[k]
                                      : t.format == DXT5 ? al[ab >> (3 * i) & 7]
                                                         : int(ab >> (4 * i) & 15) * 17;
                    o.px[size_t(by + y) * o.w + bx + x] = r[k] | g[k] << 8 | bl[k] << 16 | uint32_t(alpha) << 24;
                }
        }
    return o;
}

// 4x4 pixels (0xAABBGGRR, alpha ignored) to one DXT1 block.
inline void EncodeBlock(const uint32_t* px, uint8_t* out) {
    int lo[3] = {255, 255, 255}, hi[3]{};
    for (int i = 0; i < 16; ++i)
        for (int c = 0; c < 3; ++c) {
            const int v = px[i] >> (8 * c) & 255;
            lo[c] = std::min(lo[c], v);
            hi[c] = std::max(hi[c], v);
        }
    // Follow the diagonal along which the colours vary.
    int mid[3], cov[3]{};
    for (int c = 0; c < 3; ++c) mid[c] = (lo[c] + hi[c]) / 2;
    for (int i = 0; i < 16; ++i) {
        const int g = int(px[i] >> 8 & 255) - mid[1];
        cov[0] += (int(px[i] & 255) - mid[0]) * g;
        cov[2] += (int(px[i] >> 16 & 255) - mid[2]) * g;
    }
    for (int c = 0; c < 3; ++c) {
        const int in = (hi[c] - lo[c]) / 16;
        lo[c] += in;
        hi[c] -= in;
    }
    for (int c : {0, 2})
        if (cov[c] < 0) std::swap(lo[c], hi[c]);
    // Green has one more bit than red and blue. Using it would tint dark greys, so green gets the same steps.
    auto pack = [](const int* c) {
        return uint16_t((c[0] * 31 + 127) / 255 << 11 | ((c[1] * 31 + 127) / 255 * 65 >> 5) << 5 |
                        (c[2] * 31 + 127) / 255);
    };
    uint16_t a = pack(hi), b = pack(lo);
    if (a < b) std::swap(a, b), std::swap(lo[0], hi[0]), std::swap(lo[1], hi[1]), std::swap(lo[2], hi[2]);
    uint32_t ix = 0;
    if (a != b) {
        const int dx = hi[0] - lo[0], dy = hi[1] - lo[1], dz = hi[2] - lo[2],
                  ll = std::max(1, dx * dx + dy * dy + dz * dz);
        for (int i = 0; i < 16; ++i) {
            const int d = (int(px[i] & 255) - lo[0]) * dx + (int(px[i] >> 8 & 255) - lo[1]) * dy +
                          (int(px[i] >> 16 & 255) - lo[2]) * dz;
            const int s = std::clamp((d * 6 + ll) / (2 * ll), 0, 3);
            static const uint32_t map[4] = {1, 3, 2, 0};
            ix |= map[s] << (2 * i);
        }
    }
    memcpy(out, &a, 2);
    memcpy(out + 2, &b, 2);
    memcpy(out + 4, &ix, 4);
}

// ---- materials -----------------------------------------------------------------------------------
struct Vmt {
    std::string shader, base, base2;
    float tint[3] = {1, 1, 1};
    float alpha = 1;
    bool mask = false, blend = false, glow = false, twoSided = false, water = false, hidden = false;
};

inline Vmt LoadVmt(const Files& fs, const std::string& name) {
    Vmt m;
    auto file = fs.Read("materials/" + name + ".vmt");
    if (!file) return m;
    KV root = ParseKV(Text(*file));
    if (root.kids.empty()) return m;
    KV sh = root.kids[0], over;
    for (int i = 0; i < 6 && sh.key == "patch"; ++i) {
        for (auto* n : {"insert", "replace"})
            if (const KV* k = sh.Find(n)) over.kids.insert(over.kids.end(), k->kids.begin(), k->kids.end());
        file = fs.Read(sh.Get("include"));
        if (!file) return m;
        root = ParseKV(Text(*file));
        if (root.kids.empty()) return m;
        sh = root.kids[0];
    }
    auto get = [&](const char* k) {
        const KV* c = over.Find(k);
        return c ? c->value : sh.Get(k);
    };
    auto on = [&](const char* k) { return atoi(get(k).c_str()) != 0; };
    auto tex = [&](const char* k) {
        std::string t = Low(get(k));
        if (t.ends_with(".vtf")) t.resize(t.size() - 4);
        while (!t.empty() && t[0] == '/') t.erase(0, 1);
        return t;
    };
    m.shader = sh.key;
    m.base = tex("$basetexture");
    if (m.shader == "sky" && m.base.empty()) m.base = tex("$hdrbasetexture");
    m.base2 = tex("$basetexture2");
    m.mask = on("$alphatest");
    m.blend = !m.mask && (on("$translucent") || on("$additive"));
    m.glow = on("$selfillum") || m.shader.starts_with("unlit");
    m.twoSided = on("$nocull");
    if (const std::string a = get("$alpha"); !a.empty()) {
        m.alpha = std::clamp(strtof(a.c_str(), nullptr), 0.f, 1.f);
        if (m.alpha < 0.99f) m.blend = true;
    }
    for (auto* k : {"$color", "$color2"})
        if (const std::string c = get(k); !c.empty()) {
            float v[3];
            if (Numbers(c, v, 3))
                for (int i = 0; i < 3; ++i) m.tint[i] *= std::clamp(c[0] == '{' ? v[i] / 255 : v[i], 0.f, 4.f);
        }
    m.water = m.shader == "water";
    m.hidden = on("%compilenodraw") || on("%compileclip") || on("%compilesky") || on("%compiletrigger") ||
               on("$no_draw") || m.shader == "sky";
    if (m.water) {
        m.base.clear();
        m.blend = true;
        m.alpha = 0.75f;
        float f[3];
        const std::string c = get("$fogcolor");
        if (Numbers(c, f, 3))
            for (int i = 0; i < 3; ++i) m.tint[i] = std::clamp(f[i] / (c[0] == '{' ? 255.f : 1.f), 0.02f, 1.f);
        else
            m.tint[0] = 0.05f, m.tint[1] = 0.08f, m.tint[2] = 0.07f;
    }
    return m;
}
}  // namespace src
