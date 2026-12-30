// a source .bsp (version 19-21) and its models, as plain meshes with baked lighting. source is inches, Y left. we want
// centimetres, Y right
#pragma once
#include <array>
#include <atomic>
#include <cmath>
#include <functional>
#include <set>
#include <thread>
#include "sdk/unchained.h"
#include "formats.h"

namespace src {
struct F3 {
    float x = 0, y = 0, z = 0;
};

inline F3 operator+(F3 a, F3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

inline F3 operator-(F3 a, F3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

inline F3 operator*(F3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }

inline float Dot(F3 a, F3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

inline F3 Cross(F3 a, F3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

inline float Len(F3 a) { return std::sqrt(Dot(a, a)); }

inline F3 Norm(F3 a) {
    const float l = Len(a);
    return l > 1e-9f ? a * (1 / l) : F3{0, 0, 1};
}

struct F2 {
    float u, v;
};

struct D2 {
    double u, v;
};

struct Angles3 {
    float pitch = 0, yaw = 0, roll = 0;
};

inline std::array<F3, 3> Axes(Angles3 a) {  // columns: where source's X, Y, Z go
    const float d = 0.01745329252f, sp = std::sin(a.pitch * d), cp = std::cos(a.pitch * d), sy = std::sin(a.yaw * d),
                cy = std::cos(a.yaw * d), sr = std::sin(a.roll * d), cr = std::cos(a.roll * d);
    return {F3{cp * cy, cp * sy, -sp}, F3{sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, sr * cp},
            F3{cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp}};
}

inline F3 Turn(const std::array<F3, 3>& m, F3 v) { return m[0] * v.x + m[1] * v.y + m[2] * v.z; }

enum class Look { Opaque, Mask, Blend };

struct Material {
    int texture = -1, page = -1, shine = -1;  // shine: a texture lit already, over the base one
    Look look = Look::Opaque;
    bool twoSided = false, water = false;
    float tint[3] = {1, 1, 1}, alpha = 1, glow[3] = {0, 0, 0};
};  // glow multiplies the page (baked light) or the texture itself

struct Batch {
    int material;
    std::vector<Vec3> pos, normal;
    std::vector<D2> uv, uv2;
    std::vector<int> tris;
};

struct Solid {
    std::vector<Vec3> pos;
    std::vector<int> tris;
};

struct Plane {
    F3 n;
    float d;
};

struct Part {
    int entity = -1;
    bool sky = false;
    std::vector<uint64_t> in;  // the clusters it touches, a bit each
    std::vector<Batch> batches;
    Solid solid, clip;                      // clip: only stops players
    std::vector<std::vector<Plane>> hulls;  // of brush models, in source units
    F3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
};  // in source units, relative to the entity

struct Entity {
    std::vector<std::pair<std::string, std::string>> keys;
    F3 origin;
    Angles3 angles;
    std::string cls, name;
    int part = -1;
    bool brush = false;
    float health = 0;
    std::string stuff;  // stuff: the material of a breakable

    std::string Get(const char* k, const char* d = "") const {
        for (auto& [a, b] : keys)
            if (a == k) return b;
        return d;
    }

    float Num(const char* k, float d = 0) const {
        const auto s = Get(k);
        float v;
        return Numbers(s, &v, 1) ? v : d;
    }
};

struct Ladder {
    std::vector<Plane> planes;
    F3 lo, hi;
};

// sound names start with marks for the old engine
inline std::string SoundName(std::string f) {
    f = Low(f);
    std::replace(f.begin(), f.end(), '\\', '/');
    while (!f.empty() && std::string_view("*#@><^)}$!?& ").find(f[0]) != std::string_view::npos) f.erase(0, 1);
    return f;
}

struct Scene {
    std::vector<Material> materials;
    std::vector<Texture> textures, pages;
    std::vector<float> pageRange;
    std::string missingNames;
    int skyBox = -1;                                   // part that surrounds the player
    std::map<std::string, std::vector<Bytes>> sounds;  // "wood break", "glass hit", ... as .wav
    std::map<std::string, std::vector<Bytes>> files;   // the map's sounds, by the name its entities use
    std::function<F3(F3)> lightAt;  // for things that move through the map
    std::function<int(F3)> clusterAt;  // -1 in a wall
    std::function<void(F3, F3, std::vector<uint64_t>&)> clustersIn;
    std::vector<std::vector<uint64_t>> sees;  // by cluster: what can be seen from it
    F3 skyCam;                                // the little sky room is seen from here
    float skyScale = 16;
    std::vector<Part> parts;
    std::vector<Entity> entities;
    std::vector<Ladder> ladders;
    F3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    double scale = 2.2;
    int sides[2][2]{};
    int faces = 0, props = 0, missing = 0;

    Vec3 P(F3 v) const { return {v.x * scale, -v.y * scale, v.z * scale}; }

    bool Sees(int from, const std::vector<uint64_t>& to) const {
        if (from < 0 || from >= int(sees.size()) || to.empty()) return true;
        for (size_t i = 0; i < to.size(); ++i)
            if (sees[from][i] & to[i]) return true;
        return false;
    }
};

// the sky goes this much further away and gets this much bigger, so it stays behind the map
constexpr float kFar = 8;

// pages hold light divided by the range of their group. dark faces get their own pages, which keeps their detail
constexpr float kRange[] = {2, 0.8f, 0.32f, 0.13f, 0.05f};

inline const std::array<float, 256>& ToLinear() {
    static const auto t = [] {
        std::array<float, 256> a{};
        for (int i = 0; i < 256; ++i) {
            const float c = i / 255.f;
            a[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }
        return a;
    }();
    return t;
}

inline uint8_t ToSrgb(float v) {
    static const auto t = [] {
        std::array<uint8_t, 4097> a{};
        for (int i = 0; i <= 4096; ++i) {
            const float c = i / 4096.f;
            a[i] = uint8_t(255 * (c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f) + 0.5f);
        }
        return a;
    }();
    return t[int(std::clamp(v, 0.f, 1.f) * 4096)];
}

inline __m128 Mix(__m128 a, __m128 b, __m128 t) { return _mm_add_ps(a, _mm_mul_ps(_mm_sub_ps(b, a), t)); }

// four at once and close to the exact curves. alpha isn't a colour, so it stays as it is
inline __m128 Linear(uint32_t px) {
    const __m128i zero = _mm_setzero_si128();
    const __m128 c = _mm_mul_ps(
        _mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(int(px)), zero), zero)), _mm_set1_ps(1 / 255.f));
    const __m128 k3 = _mm_set_ps(0, 0.305306f, 0.305306f, 0.305306f), k2 = _mm_set_ps(0, 0.682171f, 0.682171f, 0.682171f),
                 k1 = _mm_set_ps(1, 0.012523f, 0.012523f, 0.012523f);
    return _mm_mul_ps(c, _mm_add_ps(_mm_mul_ps(c, _mm_add_ps(_mm_mul_ps(c, k3), k2)), k1));
}

inline uint32_t Srgb(__m128 v) {
    v = _mm_min_ps(_mm_max_ps(v, _mm_setzero_ps()), _mm_set1_ps(1));
    const __m128 a = _mm_sqrt_ps(v), b = _mm_sqrt_ps(a), c = _mm_sqrt_ps(b);
    const __m128 r = _mm_sub_ps(_mm_add_ps(_mm_mul_ps(a, _mm_set1_ps(0.662003f)), _mm_mul_ps(b, _mm_set1_ps(0.684122f))),
                                _mm_add_ps(_mm_mul_ps(c, _mm_set1_ps(0.323584f)), _mm_mul_ps(v, _mm_set1_ps(0.022541f))));
    const __m128 dark = _mm_cmplt_ps(v, _mm_set1_ps(0.0031308f));
    const __m128 full = _mm_or_ps(_mm_and_ps(dark, _mm_mul_ps(v, _mm_set1_ps(12.92f))), _mm_andnot_ps(dark, r));
    const __m128i i = _mm_cvtps_epi32(_mm_mul_ps(full, _mm_set1_ps(255)));
    return uint32_t(_mm_cvtsi128_si32(_mm_packus_epi16(_mm_packs_epi32(i, i), i))) & 0xffffff;
}

template <class F>
void Parallel(int n, F f) {
    std::atomic<int> next{0};
    std::atomic<bool> bad{false};
    std::vector<std::thread> t;
    const int count = std::clamp(int(std::thread::hardware_concurrency()) - 2, 1, 16);
    for (int k = 0; k < count; ++k)
        t.emplace_back([&] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            try {
                for (int i; (i = next++) < n;) f(i);
            } catch (const std::exception&) {
                bad = true;
            }
        });
    for (auto& x : t) x.join();
    if (bad) throw Error("the map is damaged");
}

struct MeshVertex {
    F3 pos, normal;
    F2 uv;
};

struct Model {
    struct Sub {
        int slot;
        std::vector<MeshVertex> v;
        std::vector<int> tris;
    };

    std::vector<Sub> subs;
    std::vector<std::vector<int>> skins;
    std::vector<std::string> materials;
    std::vector<F3> hull;
    F3 lo, hi;
    std::string surface, propBase;
    float health = 0;
};  // hull: outward triangles

struct Bone {
    std::string name;
    std::array<F3, 3> r;
    F3 t;
    std::array<F3, 3> back;  // what the vertices need on top
    F3 backT;
};

inline std::array<F3, 3> Quat(float x, float y, float z, float w) {
    return {F3{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
            F3{2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
            F3{2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}};
}

// first frame of the first sequence. studiomdl turns nearly everything 90 degrees in there, only $staticprop is exempt
inline std::vector<Bone> Bones(View d) {
    std::vector<Bone> out;
    const int n = d.at<int32_t>(156);
    if ((d.at<int32_t>(152) & 16) || n <= 0 || n > 256) return out;
    const size_t at = d.at<uint32_t>(160);

    struct Raw {
        F3 pos, rot, posScale, rotScale;
        std::array<F3, 3> r;
    };

    std::vector<Raw> raw;
    for (int i = 0; i < n; ++i) {
        const size_t b = at + 216 * size_t(i);
        const auto q = d.at<std::array<float, 4>>(b + 44);
        raw.push_back(
            {d.at<F3>(b + 32), d.at<F3>(b + 60), d.at<F3>(b + 72), d.at<F3>(b + 84), Quat(q[0], q[1], q[2], q[3])});
    }
    bool posed = false;
    auto pose = [&](int which) {
        try {
            const size_t desc = d.at<uint32_t>(184) + 100 * size_t(which);
            const size_t where = d.at<int32_t>(desc + 80) ? desc + d.at<int32_t>(desc + 76) : desc + 52;
            posed |= !d.at<int32_t>(where);
            size_t a = desc + d.at<int32_t>(where + 4);
            auto first = [&](size_t v, int k) {
                const int o = d.at<int16_t>(v + 2 * size_t(k));
                return o ? float(d.at<int16_t>(v + o + 2)) : 0;
            };
            for (int guard = 0; !d.at<int32_t>(where) && d.at<int32_t>(where + 4) && guard < n; ++guard) {
                const int bone = d.at<uint8_t>(a), f = d.at<uint8_t>(a + 1), next = d.at<int16_t>(a + 2);
                if (bone >= n || (f & 16)) break;
                Raw& b = raw[bone];
                size_t v = a + 4;
                auto rest = [](float x, float y, float z) {
                    return std::sqrt(std::max(0.f, 1 - x * x - y * y - z * z));
                };
                if (f & 2) {
                    const auto q = d.at<std::array<uint16_t, 3>>(v);
                    const float x = (q[0] - 32768) / 32768.f, y = (q[1] - 32768) / 32768.f,
                                z = ((q[2] & 0x7fff) - 16384) / 16384.f, w = rest(x, y, z);
                    b.r = Quat(x, y, z, q[2] & 0x8000 ? -w : w);
                    v += 6;
                } else if (f & 32) {
                    const uint64_t q = d.at<uint64_t>(v);
                    auto c = [&](int s) { return (float(q >> s & 0x1fffff) - 1048576) / 1048576.5f; };
                    const float x = c(0), y = c(21), z = c(42), w = rest(x, y, z);
                    b.r = Quat(x, y, z, q >> 63 ? -w : w);
                    v += 8;
                } else if (f & 8) {
                    const float deg = 57.29577951f;
                    const F3 e{b.rot.x + first(v, 0) * b.rotScale.x, b.rot.y + first(v, 1) * b.rotScale.y,
                               b.rot.z + first(v, 2) * b.rotScale.z};
                    b.r = Axes({e.y * deg, e.z * deg, e.x * deg});
                }
                if (f & 1) {
                    auto half = [&](int k) {
                        const uint16_t h = d.at<uint16_t>(v + 2 * size_t(k));
                        const float m = float(h & 1023), x = float(h >> 10 & 31);
                        const float r = x == 0 ? std::ldexp(m, -24) : std::ldexp(1024 + m, int(x) - 25);
                        return h & 0x8000 ? -r : r;
                    };
                    b.pos = {half(0), half(1), half(2)};
                } else if (f & 4) {
                    if (f & 8) v += 6;
                    b.pos =
                        b.pos + F3{first(v, 0) * b.posScale.x, first(v, 1) * b.posScale.y, first(v, 2) * b.posScale.z};
                }
                if (!next) break;
                a += next;
            }
        } catch (const std::exception&) {}
    };
    try {
        const size_t seq = d.at<uint32_t>(192);
        if (d.at<int32_t>(188) > 0) pose(d.at<uint16_t>(seq + d.at<int32_t>(seq + 60)));
    } catch (const std::exception&) {}
    if (!posed && d.at<int32_t>(180) > 0) pose(0);
    if (!posed)  // it is in some other file. they all get the same turn anyway
        for (int i = 0; i < n; ++i)
            if (d.at<int32_t>(at + 216 * size_t(i) + 4) < 0) {
                auto turn = [](F3 v) { return F3{-v.y, v.x, v.z}; };
                for (auto& c : raw[i].r) c = turn(c);
                raw[i].pos = turn(raw[i].pos);
            }
    for (int i = 0; i < n; ++i) {
        const size_t b = at + 216 * size_t(i);
        const int up = d.at<int32_t>(b + 4);
        Bone o{Low(d.str(b + d.at<int32_t>(b))), raw[i].r, raw[i].pos, {}, {}};
        if (up >= 0 && up < i) {
            const Bone& p = out[up];
            o.t = Turn(p.r, o.t) + p.t;
            for (auto& c : o.r) c = Turn(p.r, c);
        }
        const auto m = d.at<std::array<float, 12>>(b + 96);
        for (int k = 0; k < 3; ++k) o.back[k] = Turn(o.r, {m[k], m[4 + k], m[8 + k]});
        o.backT = Turn(o.r, {m[3], m[7], m[11]}) + o.t;
        out.push_back(o);
    }
    return out;
}

inline std::optional<Model> LoadModel(const Files& fs, const std::string& name) {
    std::optional<Bytes> mdl = fs.Read(name), vvd = fs.Read(name.substr(0, name.size() - 4) + ".vvd"),
                         vtx = fs.Read(name.substr(0, name.size() - 4) + ".dx90.vtx");
    if (!vtx) vtx = fs.Read(name.substr(0, name.size() - 4) + ".vtx");
    if (!mdl || !vvd || !vtx) return {};
    try {
        Model m;
        const View d(*mdl), v(*vvd), x(*vtx);
        if (d.at<uint32_t>(0) != 0x54534449) return {};
        auto n = [](View w, size_t o) {
            const int i = w.at<int32_t>(o);
            if (i < 0 || i > 1000000) throw Error("bad model");
            return i;
        };
        std::vector<std::string> dirs;
        for (int i = 0; i < n(d, 212); ++i) dirs.push_back(Low(d.str(d.at<uint32_t>(n(d, 216) + 4 * i))));
        for (int i = 0; i < n(d, 204); ++i) {
            const size_t t = d.at<uint32_t>(208) + 64 * size_t(i);
            const std::string tn = Low(d.str(t + d.at<int32_t>(t)));
            std::string pick = (dirs.empty() ? "" : dirs[0]) + tn;
            for (auto& r : dirs)
                if (fs.Read("materials/" + r + tn + ".vmt")) {
                    pick = r + tn;
                    break;
                }
            m.materials.push_back(pick);
        }
        try {
            m.surface = Low(d.str(n(d, 308)));
            if (const int len = n(d, 316); len > 0) {
                const KV kv = ParseKV(std::string(reinterpret_cast<const char*>(d.sub(n(d, 312), len).p), len));
                for (auto& r : kv.kids)
                    if (const KV* q = r.Find("prop_data")) {
                        m.propBase = Low(q->Get("base"));
                        Numbers(q->Get("health"), &m.health, 1);
                    }
            }
        } catch (const std::exception&) {}
        const int refs = n(d, 220);
        if (size_t(refs) * size_t(n(d, 224)) > 1000000 || n(d, 224) > 10000) throw Error("bad model");
        for (int f = 0; f < n(d, 224); ++f) {
            auto& s = m.skins.emplace_back();
            for (int i = 0; i < refs; ++i) s.push_back(d.at<uint16_t>(n(d, 228) + size_t(f * refs + i) * 2));
        }
        std::vector<Bone> bones;
        try {
            bones = Bones(d);
        } catch (const std::exception&) {}
        // the most detailed level
        std::vector<int> order;
        const int fix = n(v, 48), total = n(v, 16);
        const size_t fixAt = v.at<uint32_t>(52), vertAt = v.at<uint32_t>(56);
        if (!fix)
            for (int i = 0; i < total; ++i) order.push_back(i);
        else
            for (int i = 0; i < fix; ++i) {
                const int s = n(v, fixAt + 12 * size_t(i) + 4), more = n(v, fixAt + 12 * size_t(i) + 8);
                if (order.size() + more > 1000000) throw Error("bad model");
                for (int k = 0; k < more; ++k) order.push_back(s + k);
            }
        const int parts = n(d, 232);
        const size_t partAt = d.at<uint32_t>(236), xparts = x.at<uint32_t>(32);
        bool any = false;
        for (int p = 0; p < std::min(parts, n(x, 28)); ++p) {
            const size_t bp = partAt + 16 * size_t(p), xb = xparts + 8 * size_t(p);
            if (!n(d, bp + 4) || !n(x, xb)) continue;
            const size_t mo = bp + d.at<int32_t>(bp + 12), xm = xb + x.at<int32_t>(xb + 4),
                         lod = xm + x.at<int32_t>(xm + 4);
            const int base = n(d, mo + 84) / 48;
            for (int k = 0; k < std::min(n(d, mo + 72), n(x, lod)); ++k) {
                const size_t me = mo + d.at<int32_t>(mo + 76) + 116 * size_t(k),
                             xh = lod + x.at<int32_t>(lod + 4) + 9 * size_t(k);
                const int start = base + n(d, me + 12);
                Model::Sub sub{n(d, me), {}, {}};
                std::unordered_map<int, int> seen;
                for (int g = 0; g < n(x, xh); ++g) {
                    const size_t sg = xh + x.at<int32_t>(xh + 4) + 25 * size_t(g);
                    const size_t va = sg + x.at<int32_t>(sg + 4), ia = sg + x.at<int32_t>(sg + 12),
                                 sa = sg + x.at<int32_t>(sg + 20);
                    for (int s = 0; s < n(x, sg + 16); ++s) {
                        const size_t st = sa + 27 * size_t(s);
                        if (x.at<uint8_t>(st + 18) & 2) continue;  // strips. some compilers leave lists unmarked
                        const int first = n(x, st + 4), cnt = n(x, st);
                        for (int i = 0; i + 2 < cnt; i += 3)
                            for (int c = 0; c < 3; ++c) {
                                const int id =
                                    start +
                                    x.at<uint16_t>(va + 9 * size_t(x.at<uint16_t>(ia + 2 * size_t(first + i + c))) + 4);
                                const auto [it, fresh] = seen.try_emplace(id, int(sub.v.size()));
                                if (fresh) {
                                    const size_t q = vertAt + 48 * size_t(order.at(id));
                                    MeshVertex w{v.at<F3>(q + 16), v.at<F3>(q + 28), v.at<F2>(q + 40)};
                                    if (!bones.empty()) {
                                        F3 at, up;
                                        for (int j = 0; j < std::min<int>(v.at<uint8_t>(q + 15), 3); ++j) {
                                            const Bone& b = bones.at(v.at<uint8_t>(q + 12 + j));
                                            const float part = v.at<float>(q + 4 * size_t(j));
                                            at = at + (Turn(b.back, w.pos) + b.backT) * part;
                                            up = up + Turn(b.back, w.normal) * part;
                                        }
                                        w.pos = at;
                                        w.normal = up;
                                    }
                                    if (!std::isfinite(Len(w.pos)) || Len(w.pos) > 1e5f) throw Error("bad model");
                                    if (!any) m.lo = m.hi = w.pos;
                                    any = true;
                                    m.lo = {std::min(m.lo.x, w.pos.x), std::min(m.lo.y, w.pos.y),
                                            std::min(m.lo.z, w.pos.z)};
                                    m.hi = {std::max(m.hi.x, w.pos.x), std::max(m.hi.y, w.pos.y),
                                            std::max(m.hi.z, w.pos.z)};
                                    sub.v.push_back(w);
                                }
                                sub.tris.push_back(it->second);
                            }
                    }
                }
                if (!sub.tris.empty()) m.subs.push_back(std::move(sub));
            }
        }
        // convex pieces in the format of havok's predecessor (metres, Y down)
        if (auto phy = fs.Read(name.substr(0, name.size() - 4) + ".phy")) try {
                const View h(*phy);
                size_t o = h.at<uint32_t>(0);
                std::vector<const Bone*> owner;
                if (!bones.empty()) {
                    size_t e = o;
                    for (int s = 0; s < n(h, 8); ++s) e += 4 + size_t(n(h, e));
                    const std::string text(reinterpret_cast<const char*>(h.sub(e, h.n - e).p), h.n - e);
                    for (auto& k : ParseKV(text).kids) {
                        if (Low(k.key) != "solid") continue;
                        const std::string who = Low(k.Get("name"));
                        const Bone* b = nullptr;
                        for (auto& one : bones)
                            if (one.name == who) b = &one;
                        owner.push_back(b);
                    }
                }
                for (int s = 0; s < std::min(n(h, 8), 200); ++s) {
                    const int size = n(h, o);
                    const View b = h.sub(o + 4, size);
                    o += 4 + size_t(size);
                    if (b.at<uint32_t>(0) != 0x59485056) continue;
                    std::vector<size_t> todo{28 + size_t(n(b, 28 + 32))};
                    for (int guard = 0; !todo.empty() && guard < 20000; ++guard) {
                        const size_t node = todo.back();
                        todo.pop_back();
                        const int right = b.at<int32_t>(node);
                        if (right) {
                            todo.push_back(node + right);
                            todo.push_back(node + 28);
                            continue;
                        }
                        const size_t ledge = node + b.at<int32_t>(node + 4), pts = ledge + b.at<int32_t>(ledge);
                        std::vector<F3> t;
                        for (int i = 0; i < b.at<uint16_t>(ledge + 12); ++i)
                            for (int e = 0; e < 3; ++e) {
                                const F3 q = b.at<F3>(
                                    pts + 16 * size_t(b.at<uint32_t>(ledge + 16 + 16 * size_t(i) + 4 + 4 * size_t(e)) &
                                                      0xffff));
                                t.push_back(F3{q.x, q.z, -q.y} * (1 / 0.0254f));
                            }
                        if (s < int(owner.size()) && owner[s])
                            for (auto& q : t) q = Turn(owner[s]->r, q) + owner[s]->t;
                        F3 c;
                        for (auto& q : t) {
                            if (!std::isfinite(Len(q)) || Len(q) > 1e5f) throw Error("bad");
                            c = c + q;
                        }
                        if (t.empty()) continue;
                        c = c * (1.f / t.size());
                        for (size_t i = 0; i + 2 < t.size(); i += 3)
                            if (Dot(Cross(t[i + 1] - t[i], t[i + 2] - t[i]), t[i] - c) < 0)
                                std::swap(t[i + 1], t[i + 2]);
                        m.hull.insert(m.hull.end(), t.begin(), t.end());
                    }
                }
            } catch (const std::exception&) {
                m.hull.clear();
            }
        return m;
    } catch (const std::exception&) {
        return {};
    }
}

class Loader {
public:
    Loader(Files& files, double scale, std::function<void(const char*)> progress = {})
        : fs(files), say(std::move(progress)) {
        S.scale = scale;
    }

    // for the baked walls. the ones near where people can walk get more of it
    size_t texels = size_t(260) << 20;
    std::vector<F3> eyes;

    Scene Load(const std::filesystem::path& path) {
        Step("Reading map");
        const auto stem = path.stem().u8string();
        mapName_ = Low(std::string(stem.begin(), stem.end()));
        bsp_ = ReadAll(path);
        b_ = bsp_;
        if (b_.at<uint32_t>(0) != 0x50534256) throw Error("not a Source map");
        const int ver = b_.at<int32_t>(4);
        if ((ver < 19 || ver > 21) && ver != 25) throw Error("this .bsp version is not supported");
        fs.AddZip(Lump(40));
        Geometry();
        Entities();
        Step("Loading models");
        World();
        Props();
        EntityModels();
        Step("Baking light");
        Bake();
        Finish();
        SkyBox();
        Sounds();
        return std::move(S);
    }

    // keeps its lighting around for later questions
    static Scene LoadLit(Files& files, double scale, const std::filesystem::path& path,
                         std::function<void(const char*)> progress = {}, size_t texels = 0, std::vector<F3> eyes = {}) {
        auto l = std::make_shared<Loader>(files, scale, std::move(progress));
        l->texels = std::max(l->texels, texels);
        l->eyes = std::move(eyes);
        Scene s = l->Load(path);
        l->LightAt({});
        l->Slim();
        s.lightAt = [l](F3 p) {
            try {
                return l->LightAt(p);
            } catch (const std::exception&) {
                return F3{};
            }
        };
        s.clusterAt = [l](F3 p) {
            const int i = l->LeafAt(p);
            return i >= 0 && i < int(l->leafs_.size()) ? l->leafs_[i].cluster : -1;
        };
        s.clustersIn = [l](F3 lo, F3 hi, std::vector<uint64_t>& out) { l->ClustersIn(lo, hi, out); };
        return s;
    }

private:
    template <class T>
    static void Drop(T& t) {
        T().swap(t);
    }

    void Slim() {
        S = {};
        b_ = {};
        Drop(bsp_);
        Drop(light_);
        Drop(baked_);
        Drop(luxels_);
        Drop(count_);
        Drop(modelCache_);
        Drop(vmtCache_);
        Drop(faceIn_);
        Drop(shines_);
        Drop(litIds_);
        Drop(faces_);
        Drop(verts_);
        Drop(edges_);
        Drop(surf_);
        Drop(tex_);
        Drop(disps_);
        Drop(dispVerts_);
        say = {};
    }

    // version 25 (strata source, momentum mod) has wider numbers. keep everything wide and widen older maps as they
    // load
    struct Face {
        uint32_t plane;
        uint8_t side, onNode, pad[2];
        int32_t firstEdge, edges, texinfo, disp, fog;
        uint8_t styles[4];
        int32_t light;
        float area;
        int32_t mins[2], size[2];
        int32_t orig;
        uint32_t prims, firstPrim, smooth;
    };

    struct Node {
        int32_t plane, kids[2];
        float box[6];
        uint32_t firstFace, faces;
        int16_t area, pad;
    };

    struct Leaf {
        int32_t contents, cluster;
        uint32_t place;
        float box[6];
        uint32_t firstFace, faces, firstBrush, brushes;
        int32_t water;

        int area() const { return place & 0x1ffff; }
    };

    struct Side {
        uint32_t plane;
        int32_t texinfo, disp, bevel;
    };

    struct OldFace {
        uint16_t plane;
        uint8_t side, onNode;
        int32_t firstEdge;
        int16_t edges, texinfo, disp, fog;
        uint8_t styles[4];
        int32_t light;
        float area;
        int32_t mins[2], size[2];
        int32_t orig;
        uint16_t prims, firstPrim;
        uint32_t smooth;
    };

    struct TexInfo {
        float tex[2][4], lm[2][4];
        int32_t flags, data;
    };

    struct BModel {
        F3 lo, hi, origin;
        int32_t head, firstFace, faces;
    };

    struct OldNode {
        int32_t plane, kids[2];
        int16_t box[6];
        uint16_t firstFace, faces;
        int16_t area, pad;
    };

    struct OldLeaf {
        int32_t contents;
        int16_t cluster, area;
        int16_t box[6];
        uint16_t firstFace, faces, firstBrush, brushes;
        int16_t water, pad;
    };

    struct Brush {
        int32_t first, sides, contents;
    };

    struct OldSide {
        uint16_t plane;
        int16_t texinfo, disp, bevel;
    };

    struct Disp {
        F3 start;
        int32_t firstVert, firstTri, power;
        uint8_t rest[152];
    };

    struct DispVert {
        F3 dir;
        float dist, alpha;
    };

    struct BPlane {
        F3 n;
        float d;
        int32_t type;
    };

    struct Lamp {
        F3 origin, color, normal;
        int32_t cluster, type, style;
        float stop, stop2, exponent, radius, c, l, q;
        int32_t flags, texinfo, owner;
    };

    static_assert(sizeof(Lamp) == 88);

    struct Baked {
        int face, x = 0, y = 0, page = 0, k = 1, w = 0, h = 0, W = 0, H = 0;
        int batchPart, batch, group = 0;
        std::array<F2, 4> corner;
        float solve[2][3];
        int disp = -1, corner0 = 0;
    };

    static_assert(sizeof(Face) == 72 && sizeof(Node) == 48 && sizeof(Leaf) == 56 && sizeof(Side) == 16 &&
                  sizeof(OldFace) == 56 && sizeof(OldNode) == 32 && sizeof(OldLeaf) == 32 && sizeof(OldSide) == 8 &&
                  sizeof(Disp) == 176 && sizeof(Lamp) == 88);

    void Missing(const std::string& n) {
        ++S.missing;
        if (S.missingNames.size() < 4000) S.missingNames += n + "\n";
    }

    void Step(const char* t) {
        if (say) say(t);
    }

    Bytes Lump(int i) const {
        const size_t h = 8 + 16 * size_t(i);
        Bytes r = Unpack(b_.sub(b_.at<uint32_t>(h), b_.at<uint32_t>(h + 4)));
        if ((read_ += r.size()) > 2ull << 30) throw Error("this map is too large");
        return r;
    }

    template <class T>
    std::vector<T> L(int i) const {
        const Bytes l = Lump(i);
        return Array<T>(l);
    }

    int LumpVersion(int i) const {
        return b_.at<int32_t>(4) == 25 ? b_.at<int32_t>(8 + 16 * size_t(i) + 8) : 0;
    }  // the tables below tell their layout only in version 25

    template <class T, class Old, class F>
    std::vector<T> Widen(int i, int since, F f) const {
        if (LumpVersion(i) >= since) return L<T>(i);
        std::vector<T> r;
        for (const Old& o : L<Old>(i)) r.push_back(f(o));
        return r;
    }

    std::vector<uint32_t> Counts(int i) const {
        return Widen<uint32_t, uint16_t>(i, 1, [](uint16_t v) { return uint32_t(v); });
    }

    std::vector<std::array<uint32_t, 2>> Pairs(int i) const {
        return Widen<std::array<uint32_t, 2>, std::array<uint16_t, 2>>(
            i, 1, [](auto& v) { return std::array<uint32_t, 2>{v[0], v[1]}; });
    }

    std::vector<Face> Faces(int i) const {
        auto r = Widen<Face, OldFace>(i, 2, [](const OldFace& o) {
            Face f{};
            f.plane = o.plane;
            f.side = o.side;
            f.onNode = o.onNode;
            f.firstEdge = o.firstEdge;
            f.edges = o.edges;
            f.texinfo = o.texinfo;
            f.disp = o.disp;
            f.fog = o.fog;
            std::copy_n(o.styles, 4, f.styles);
            f.light = o.light;
            f.area = o.area;
            std::copy_n(o.mins, 2, f.mins);
            std::copy_n(o.size, 2, f.size);
            f.orig = o.orig;
            f.prims = o.prims;
            f.firstPrim = o.firstPrim;
            f.smooth = o.smooth;
            return f;
        });
        for (auto& f : r)
            if (f.edges > 32767) throw Error("damaged map");
        return r;
    }

    void Geometry() {
        planes_ = L<BPlane>(1);
        verts_ = L<F3>(3);
        nodes_ = Widen<Node, OldNode>(5, 1, [](const OldNode& o) {
            Node n{};
            n.plane = o.plane;
            std::copy_n(o.kids, 2, n.kids);
            std::copy_n(o.box, 6, n.box);
            n.firstFace = o.firstFace;
            n.faces = o.faces;
            n.area = o.area;
            return n;
        });
        // a map can hold any bits, and an insane number ends up as a place in memory
        auto clean = [](float& f, float most) {
            if (!(std::abs(f) <= most)) f = 0;
        };
        auto cleanAll = [&](F3& v, float most) {
            for (float* f : {&v.x, &v.y, &v.z}) clean(*f, most);
        };
        for (auto& p : planes_) cleanAll(p.n, 2), clean(p.d, 1e6f);
        for (auto& v : verts_) cleanAll(v, 1e6f);
        tex_ = L<TexInfo>(6);
        for (auto& t : tex_)
            for (int i = 0; i < 8; ++i) clean(t.tex[i / 4][i % 4], 1e7f), clean(t.lm[i / 4][i % 4], 1e7f);
        edges_ = Pairs(12);
        surf_ = L<int32_t>(13);
        models_ = L<BModel>(14);
        for (auto& m : models_)
            for (F3* v : {&m.lo, &m.hi, &m.origin}) cleanAll(*v, 1e6f);
        leafFaces_ = Counts(16);
        leafBrushes_ = Counts(17);
        brushes_ = L<Brush>(18);
        sides_ =
            Widen<Side, OldSide>(19, 1, [](const OldSide& o) { return Side{o.plane, o.texinfo, o.disp, o.bevel}; });
        if (LumpVersion(26) > 0 && !Lump(26).empty()) throw Error("this map's terrain is not supported");
        disps_ = L<Disp>(26);
        for (auto& d : disps_) cleanAll(d.start, 1e6f);
        dispVerts_ = L<DispVert>(33);
        for (auto& v : dispVerts_) cleanAll(v.dir, 10), clean(v.dist, 1e5f), clean(v.alpha, 1e4f);
        leafs_ = Widen<Leaf, OldLeaf>(10, 2, [](const OldLeaf& o) {
            Leaf l{};
            l.contents = o.contents;
            l.cluster = o.cluster;
            l.place = uint32_t(o.area & 0x1ff) | uint32_t(o.area >> 9 & 0x7f) << 17;
            std::copy_n(o.box, 6, l.box);
            l.firstFace = o.firstFace;
            l.faces = o.faces;
            l.firstBrush = o.firstBrush;
            l.brushes = o.brushes;
            l.water = o.water;
            return l;
        });
        faces_ = Faces(7);
        light_ = Lump(53);
        hdr_ = !light_.empty();
        if (hdr_) {
            if (auto f = Faces(58); !f.empty()) faces_ = std::move(f);
        } else
            light_ = Lump(8);
        const auto data = L<std::array<int32_t, 8>>(2);
        const auto table = L<std::array<int32_t, 1>>(44);
        const Bytes names = Lump(43);
        const View nv(names);
        for (auto& t : data) {
            texSize_.push_back({t[4], t[5]});
            std::string n = Low(nv.str(table.at(t[3])[0]));
            vmts_.push_back(LoadVmt(fs, n));
            if (n.starts_with("tools/")) vmts_.back().hidden = true;
        }
        if (models_.empty()) throw Error("the map is damaged");
    }

    bool InSky(F3 p) const {
        const int l = LeafAt(p);
        return skyArea_ > 0 && l >= 0 && l < int(leafs_.size()) && leafs_[l].area() == skyArea_;
    }

    void Mark(int cluster, std::vector<uint64_t>& out) const {
        if (cluster < 0 || cluster >= clusters_) return;
        out.resize((clusters_ + 63) / 64);
        out[cluster >> 6] |= 1ull << (cluster & 63);
    }

    float WaterDepth(const std::vector<F3>& poly, F3 mid, float most) const {
        float deep = 0;
        for (size_t i = 0; i <= poly.size(); ++i) {
            const F3 at = i < poly.size() ? mid + (poly[i] - mid) * 0.9f : mid;
            float d = 2;
            for (int l; d < most; d += 4)
                if (l = LeafAt(at - F3{0, 0, d}); l < 0 || l >= int(leafs_.size()) || !(leafs_[l].contents & 0x30)) break;
            deep = std::max(deep, d);
        }
        return std::min(deep, most);
    }

    void ClustersIn(F3 lo, F3 hi, std::vector<uint64_t>& out) const {
        const F3 mid = (lo + hi) * 0.5f, half = (hi - lo) * 0.5f;
        std::vector<int> todo{models_[0].head};
        for (int g = 0; !todo.empty() && g < 1 << 20; ++g) {
            const int i = todo.back();
            todo.pop_back();
            if (i < 0) {
                if (~i < int(leafs_.size())) Mark(leafs_[~i].cluster, out);
                continue;
            }
            const Node& n = nodes_.at(i);
            const BPlane& q = planes_.at(n.plane);
            const float d = Dot(mid, q.n) - q.d,
                        e = std::abs(q.n.x) * half.x + std::abs(q.n.y) * half.y + std::abs(q.n.z) * half.z + 1;
            if (d > -e) todo.push_back(n.kids[0]);
            if (d < e) todo.push_back(n.kids[1]);
        }
    }

    // the map's own list of what can be seen from where. sky brushes block it too
    void Sight() {
        const auto lump = Lump(4);
        const View v(lump);
        if (lump.size() < 4) return;
        const int n = v.at<int32_t>(0);
        if (n <= 0 || n > 65536) return;
        std::vector<std::vector<uint64_t>> sees(n, std::vector<uint64_t>((n + 63) / 64));
        for (int c = 0; c < n; ++c) {
            size_t o = v.at<int32_t>(4 + 8 * size_t(c));
            for (int b = 0; b < n;) {
                const uint64_t bits = v.at<uint8_t>(o++);
                if (!bits) {
                    const int skip = v.at<uint8_t>(o++);
                    if (!skip) return;
                    b += 8 * skip;
                    continue;
                }
                sees[c][b >> 6] |= bits << (b & 63);
                b += 8;
            }
        }
        S.sees = std::move(sees);
        clusters_ = n;  // S is gone once the map stands
        faceIn_.resize(faces_.size());
        for (auto& l : leafs_)
            if (l.cluster >= 0)
                for (uint32_t k = 0; k < l.faces; ++k)
                    if (const uint32_t f = leafFaces_.at(l.firstFace + size_t(k)); f < faceIn_.size())
                        faceIn_[f].push_back(l.cluster);
    }

    // the small model of the surroundings, blown up to its real size around the map
    F3 Sky(F3 p) const { return (p - skyCam_) * skyScale_; }

    int SkyPart() {
        if (skyPart_ < 0) {
            skyPart_ = int(S.parts.size());
            S.parts.emplace_back().sky = true;
        }
        return skyPart_;
    }

    // its own value or that of its family
    float PropHealth(const Model& m) {
        if (!propReady_) {
            propReady_ = true;
            if (auto f = fs.Read("scripts/propdata.txt")) propData_ = ParseKV(Text(*f));
        }
        float h = m.health;
        std::string base = m.propBase;
        for (int i = 0; i < 6 && h <= 0 && !base.empty(); ++i) {
            const KV* k = nullptr;
            for (auto& r : propData_.kids)
                if ((k = r.Find(base.c_str()))) break;
            if (!k) break;
            Numbers(k->Get("health"), &h, 1);
            base = Low(k->Get("base"));
        }
        return h;
    }

    static std::string Stuff(const std::string& s) {
        for (auto* k : {"wood", "glass", "metal", "concrete", "cardboard", "flesh"})
            if (s.find(k) != s.npos) return k;
        if (s.find("tile") != s.npos || s.find("pottery") != s.npos || s.find("rock") != s.npos ||
            s.find("brick") != s.npos || s.find("plaster") != s.npos)
            return "concrete";
        if (s.find("melon") != s.npos) return "flesh";
        if (s.find("crate") != s.npos || s.find("furniture") != s.npos) return "wood";
        return "cardboard";
    }

    void Sounds() {
        auto add = [&](const char* key, const char* dir, std::initializer_list<const char*> names) {
            for (auto* n : names)
                if (auto f = fs.Read(std::string("sound/physics/") + dir + "/" + n + ".wav"))
                    S.sounds[key].push_back(std::move(*f));
        };
        add("wood break", "wood", {"wood_crate_break1", "wood_crate_break2", "wood_crate_break3", "wood_plank_break1"});
        add("wood hit", "wood", {"wood_box_impact_bullet1", "wood_box_impact_bullet2", "wood_box_impact_bullet3"});
        add("glass break", "glass", {"glass_sheet_break1", "glass_sheet_break2", "glass_sheet_break3"});
        add("glass hit", "glass", {"glass_impact_bullet1", "glass_impact_bullet2", "glass_impact_bullet3"});
        add("metal break", "metal", {"metal_box_break1", "metal_box_break2"});
        add("metal hit", "metal",
            {"metal_solid_impact_bullet1", "metal_solid_impact_bullet2", "metal_solid_impact_bullet3"});
        add("concrete break", "concrete", {"concrete_break2", "concrete_break3"});
        add("concrete hit", "concrete",
            {"concrete_impact_bullet1", "concrete_impact_bullet2", "concrete_impact_bullet3"});
        add("cardboard break", "cardboard", {"cardboard_box_break1", "cardboard_box_break2", "cardboard_box_break3"});
        add("cardboard hit", "cardboard", {"cardboard_box_impact_bullet1", "cardboard_box_impact_bullet2"});
        add("flesh break", "flesh", {"flesh_impact_bullet1", "flesh_impact_bullet2"});
        add("flesh hit", "flesh", {"flesh_impact_bullet3", "flesh_impact_bullet4"});
        for (auto* n : {"explode3", "explode4", "explode5"})
            if (auto f = fs.Read(std::string("sound/weapons/") + n + ".wav")) S.sounds["boom"].push_back(std::move(*f));
        std::set<std::string> want;
        for (auto& e : S.entities)
            for (auto& [k, v] : e.keys) {
                if (k == "message" ? e.cls != "ambient_generic" : k.find("sound") == k.npos && !k.starts_with("noise"))
                    continue;
                if (const auto n = SoundName(v); n.size() > 3) want.insert(n);
                if (float n; k == "sounds" && e.cls.find("button") != e.cls.npos && Numbers(v, &n, 1) && n > 0)
                    want.insert("buttons/button" + std::to_string(int(n)) + ".wav");
            }
        std::map<std::string, std::vector<std::string>> named;
        const auto file = [](const std::string& n) { return n.ends_with(".wav") || n.ends_with(".mp3"); };
        if (std::any_of(want.begin(), want.end(), [&](auto& n) { return !file(n); })) Scripts(named);
        size_t room = size_t(256) << 20;
        for (auto& n : want) {
            const auto it = named.find(n);
            for (auto& f : it != named.end() ? it->second : std::vector<std::string>{n})
                if (file(f))
                    if (auto b = fs.Read("sound/" + f); b && b->size() < room) {
                        room -= b->size();
                        S.files[n].push_back(std::move(*b));
                    }
        }
    }

    // what sounds with names instead of paths play
    void Scripts(std::map<std::string, std::vector<std::string>>& named) {
        std::vector<std::string> lists;
        if (auto f = fs.Read("scripts/game_sounds_manifest.txt"))
            for (auto& r : ParseKV(Text(*f)).kids)
                for (auto& k : r.kids)
                    if (k.key.ends_with("_file")) lists.push_back(Low(k.value));
        lists.push_back("maps/" + mapName_ + "_level_sounds.txt");
        for (auto& l : lists)
            if (auto f = fs.Read(l))
                for (auto& e : ParseKV(Text(*f)).kids) {
                    auto& to = named[e.key];
                    if (!to.empty()) continue;
                    std::function<void(const KV&)> go = [&](const KV& k) {
                        for (auto& c : k.kids) {
                            if (c.key == "wave") to.push_back(SoundName(c.value));
                            go(c);
                        }
                    };
                    go(e);
                }
    }

    // six pictures on a box, laid out as source does
    void SkyBox() {
        std::string name;
        for (auto& e : S.entities)
            if (e.cls == "worldspawn") {
                name = Low(e.Get("skyname"));
                break;
            }
        if (name.empty()) return;
        F3 lo{1e9f, 1e9f, 1e9f}, hi = lo * -1;
        for (auto& p : S.parts)
            if (p.lo.x < 1e8f && p.entity < 0) {
                lo = {std::min(lo.x, p.lo.x), std::min(lo.y, p.lo.y), std::min(lo.z, p.lo.z)};
                hi = {std::max(hi.x, p.hi.x), std::max(hi.y, p.hi.y), std::max(hi.z, p.hi.z)};
            }
        const float R = std::clamp(Len(hi - lo) * 1.1f, 8000.f, 400000.f) * kFar;
        static const char* suffix[6] = {"rt", "lf", "bk", "ft", "up", "dn"};
        static const int axis[6][3] = {{3, -1, 2}, {-3, 1, 2}, {1, 3, 2}, {-1, -3, 2}, {-2, -1, 3}, {2, -1, -3}};
        Part box;
        box.sky = true;
        for (int f = 0; f < 6; ++f) {
            int tex = -1;
            for (std::string n : {name, name.ends_with("_hdr") ? name.substr(0, name.size() - 4) : name + "_hdr",
                                  name.ends_with("hdr") ? name.substr(0, name.size() - 3) : name}) {
                const std::string file = "skybox/" + n + suffix[f];
                const Vmt v = LoadVmt(fs, file);
                for (auto& t : {v.base, file})
                    if (tex < 0 && !t.empty() && fs.Read("materials/" + t + ".vtf")) tex = TextureId(t);
                if (tex >= 0) break;
            }
            if (tex < 0) {
                if (f < 5) Missing("skybox/" + name + suffix[f]);
                continue;
            }
            const Texture& t = S.textures[tex];
            const bool half = f < 4 && t.w == t.h * 2;
            Material m;
            m.texture = tex;
            m.twoSided = true;
            m.tint[0] = m.tint[1] = m.tint[2] = 0;
            m.glow[0] = m.glow[1] = m.glow[2] = 1;
            Batch& b = BatchFor(box, MaterialId(m));
            const float eu = 0.5f / t.w, ev = 0.5f / t.h;
            auto quad = [&](float t0, float t1, float v0, float v1) {
                const int first = int(b.pos.size());
                F3 n;
                for (int k = 0; k < 4; ++k) {
                    const float sx = k == 1 || k == 2 ? 1.f : -1.f, ty = k > 1 ? t1 : t0, c[3] = {sx * R, ty * R, R};
                    auto g = [&](int j) {
                        const int a = axis[f][j];
                        return a < 0 ? -c[-a - 1] : c[a - 1];
                    };
                    const F3 p{g(0), g(1), g(2)};
                    n = n - p;
                    b.pos.push_back(S.P(p));
                    b.uv.push_back({std::clamp((sx + 1) / 2, eu, 1 - eu), std::clamp(k > 1 ? v1 : v0, ev, 1 - ev)});
                    b.uv2.push_back({0, 0});
                    Grow(box, p);
                }
                n = Norm(n);
                for (int k = 0; k < 4; ++k) b.normal.push_back({n.x, -n.y, n.z});
                Tri(b.pos, b.tris, first, first + 1, first + 2, n);
                Tri(b.pos, b.tris, first, first + 2, first + 3, n);
            };
            if (half) {
                quad(0, 1, 1, 0);
                quad(-1, 0, 1, 1);
            } else
                quad(-1, 1, 1, 0);
        }
        if (!box.batches.empty()) {
            S.skyBox = int(S.parts.size());
            S.parts.push_back(std::move(box));
        }
    }

    int LeafAt(F3 p) const {
        int i = models_[0].head;
        for (int g = 0; i >= 0 && g < 4096; ++g) {
            const Node& n = nodes_.at(i);
            const BPlane& q = planes_.at(n.plane);
            i = n.kids[Dot(p, q.n) - q.d < 0];
        }
        return ~i;
    }

    void Entities() {
        const Bytes e = Lump(0);
        const std::string t(e.begin(), e.end());
        size_t i = 0;
        auto quoted = [&](std::string& o) {
            while (i < t.size() && t[i] != '"' && t[i] != '}') ++i;
            if (i >= t.size() || t[i] == '}') return false;
            const size_t s = ++i;
            while (i < t.size() && t[i] != '"') ++i;
            o = t.substr(s, i - s);
            ++i;
            return true;
        };
        while ((i = t.find('{', i)) != t.npos) {
            Entity n;
            std::string k, v;
            while (quoted(k) && quoted(v)) n.keys.push_back({Low(k), v});
            n.cls = Low(n.Get("classname"));
            n.name = Low(n.Get("targetname"));
            float f[3];
            if (Numbers(n.Get("origin"), f, 3)) n.origin = {f[0], f[1], f[2]};
            if (Numbers(n.Get("angles"), f, 3)) n.angles = {f[0], f[1], f[2]};
            S.entities.push_back(std::move(n));
        }
        for (auto& n : S.entities)
            if (n.cls == "sky_camera") {
                const int l = LeafAt(n.origin);
                if (l >= 0 && l < int(leafs_.size())) skyArea_ = leafs_[l].area();
                skyCam_ = n.origin;
                skyScale_ = std::clamp(n.Num("scale", 16), 1.f, 64.f);
            }
        if (skyArea_ > 0)
            for (auto& l : leafs_)
                if (l.area() == skyArea_)
                    for (uint32_t k = 0; k < l.faces; ++k) skyFaces_.insert(leafFaces_.at(l.firstFace + size_t(k)));
        S.skyCam = skyCam_;
        S.skyScale = skyScale_;
        try {
            Sight();
        } catch (const std::exception&) {}
    }

    int TextureId(const std::string& n) {
        if (n.empty()) return -1;
        const auto [it, fresh] = texIds_.try_emplace(n, -1);
        if (!fresh) return it->second;
        if (auto f = fs.Read("materials/" + n + ".vtf"))
            if (auto t = LoadVtf(*f, 1024)) {
                S.textures.push_back(std::move(*t));
                return it->second = int(S.textures.size()) - 1;
            }
        Missing(n);
        return -1;
    }

    // one byte a pixel, small
    struct Shine {
        Pixels base, mask;
        bool alpha = true;
        int w = 0, h = 0;
        std::vector<uint8_t> grid;
    };

    const Shine* ShineOf(const Vmt& v) {
        const auto [it, fresh] = shines_.try_emplace(v.base + "|" + v.selfMask);
        if (!fresh) return it->second ? &*it->second : nullptr;
        const int t = TextureId(v.base), k = v.selfMask.empty() ? t : TextureId(v.selfMask);
        if (t < 0 || k < 0) return nullptr;
        Shine s;
        s.base = Decode(S.textures[t], 0);
        s.alpha = v.selfMask.empty();
        s.mask = s.alpha ? s.base : Decode(S.textures[k], 0);
        s.w = std::min(64, s.mask.w);
        s.h = std::min(64, s.mask.h);
        s.grid.resize(size_t(s.w) * s.h);
        for (int y = 0; y < s.mask.h; ++y)
            for (int x = 0; x < s.mask.w; ++x) {
                const uint32_t p = s.mask.px[size_t(y) * s.mask.w + x];
                uint8_t& g = s.grid[size_t(y) * s.h / s.mask.h * s.w + size_t(x) * s.w / s.mask.w];
                g = std::max(g, uint8_t(s.alpha ? p >> 24 : std::max({p & 255, p >> 8 & 255, p >> 16 & 255})));
            }
        return &*(it->second = std::move(s));
    }

    // a few bulbs on a dark wall get less, or the wall turns to mush
    float ShineTop(const Vmt& v) {
        const Shine* s = ShineOf(v);
        if (!s) return 0;
        const auto on = std::count_if(s->grid.begin(), s->grid.end(), [](uint8_t g) { return g > 12; });
        return !on ? 0 : size_t(on) * 5 < s->grid.size() ? 0.5f : 2;
    }

    static bool Shines(const Shine& s, F2 a, F2 b, F2 c) {
        const float lo[2] = {std::min({a.u, b.u, c.u}), std::min({a.v, b.v, c.v})},
                    hi[2] = {std::max({a.u, b.u, c.u}), std::max({a.v, b.v, c.v})};
        const int n[2] = {s.w, s.h};
        int from[2], to[2];
        for (int k = 0; k < 2; ++k) {
            if (!std::isfinite(lo[k] + hi[k]) || std::abs(lo[k]) > 1e4f) return true;
            from[k] = int(std::floor(lo[k] * n[k]));
            to[k] = std::min(from[k] + n[k] - 1, int(std::floor(hi[k] * n[k])));
        }
        for (int y = from[1]; y <= to[1]; ++y)
            for (int x = from[0]; x <= to[0]; ++x)
                if (s.grid[size_t((y % s.h + s.h) % s.h) * s.w + (x % s.w + s.w) % s.w] > 12) return true;
        return false;
    }

    // top: what to multiply it by
    int LitTexture(const Vmt& v, const Shine& s, F3 light, float& top) {
        const F3 own{v.selfTint[0], v.selfTint[1], v.selfTint[2]};
        top = std::max({light.x, light.y, light.z, own.x, own.y, own.z, 0.01f});
        char key[96];
        snprintf(key, sizeof key, "|%.4f %.4f %.4f|%.3f %.3f %.3f", light.x, light.y, light.z, own.x, own.y, own.z);
        const auto [it, fresh] = litIds_.try_emplace(v.base + "|" + v.selfMask + key, -1);
        if (!fresh) return it->second;
        const auto& lin = ToLinear();
        int w = s.base.w, h = s.base.h;
        std::vector<F3> px(size_t(w) * h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint32_t c = s.base.px[size_t(y) * w + x],
                               m = s.mask.px[size_t(y) * s.mask.h / h * s.mask.w + size_t(x) * s.mask.w / w];
                auto one = [&](int k, float l, float o) {
                    const float q = (s.alpha ? m >> 24 : m >> (8 * k) & 255) / 255.f;
                    return lin[c >> (8 * k) & 255] * (l * (1 - q) + o * q) / top;
                };
                px[size_t(y) * w + x] = {one(0, light.x, own.x), one(1, light.y, own.y), one(2, light.z, own.z)};
            }
        Texture t;
        t.w = w;
        t.h = h;
        t.format = DXT1;
        for (;;) {
            Bytes out(MipSize(DXT1, w, h));
            for (int y = 0; y < h; y += 4)
                for (int x = 0; x < w; x += 4) {
                    uint32_t b[16];
                    for (int k = 0; k < 16; ++k) {
                        const F3& c = px[size_t(std::min(y + k / 4, h - 1)) * w + std::min(x + k % 4, w - 1)];
                        b[k] = ToSrgb(c.x) | ToSrgb(c.y) << 8 | ToSrgb(c.z) << 16;
                    }
                    EncodeBlock(b, &out[(size_t(y / 4) * ((w + 3) / 4) + x / 4) * 8]);
                }
            t.mips.push_back(std::move(out));
            if (w < 8 || h < 8) break;
            std::vector<F3> half(size_t(w / 2) * (h / 2));
            for (int y = 0; y < h / 2; ++y)
                for (int x = 0; x < w / 2; ++x)
                    half[size_t(y) * (w / 2) + x] = (px[size_t(2 * y) * w + 2 * x] + px[size_t(2 * y) * w + 2 * x + 1] +
                                                     px[size_t(2 * y + 1) * w + 2 * x] +
                                                     px[size_t(2 * y + 1) * w + 2 * x + 1]) *
                                                    0.25f;
            px = std::move(half);
            w /= 2;
            h /= 2;
        }
        if (t.w % 4 || t.h % 4) return -1;
        S.textures.push_back(std::move(t));
        return it->second = int(S.textures.size()) - 1;
    }

    int MaterialId(const Material& m) {
        std::string k(reinterpret_cast<const char*>(&m.texture), 8);
        k += char(int(m.look) * 4 + m.twoSided * 2 + m.water);
        k.append(reinterpret_cast<const char*>(&m.shine), 4);
        for (float f : {m.tint[0], m.tint[1], m.tint[2], m.alpha, m.glow[0], m.glow[1], m.glow[2]})
            k.append(reinterpret_cast<const char*>(&f), 4);
        const auto [it, fresh] = matIds_.try_emplace(k, int(S.materials.size()));
        if (fresh) S.materials.push_back(m);
        return it->second;
    }

    Material FromVmt(const Vmt& v, bool second = false) {
        Material m;
        m.texture = TextureId(second && !v.base2.empty() ? v.base2 : v.base);
        m.look = v.mask ? Look::Mask : v.blend ? Look::Blend : Look::Opaque;
        m.twoSided = v.twoSided;  // water has a face of its own for each side
        m.water = v.water && !v.beneath;
        std::copy_n(v.tint, 3, m.tint);
        m.alpha = v.alpha;
        if (m.texture < 0 && !v.water)
            for (float& c : m.tint) c *= 0.35f;
        return m;
    }

    Batch& BatchFor(Part& p, int mat) {
        for (auto& x : p.batches)
            if (x.material == mat) return x;
        p.batches.push_back({mat, {}, {}, {}, {}, {}});
        return p.batches.back();
    }

    int CellPart(F3 at) {
        constexpr float size = 1024;
        const std::array<int, 3> c{int(std::floor(at.x / size)), int(std::floor(at.y / size)),
                                   int(std::floor(at.z / size))};
        const auto [it, fresh] = cells_.try_emplace(c, int(S.parts.size()));
        if (fresh) S.parts.emplace_back();
        return it->second;
    }

    static void Grow(Part& p, F3 v) {
        p.lo = {std::min(p.lo.x, v.x), std::min(p.lo.y, v.y), std::min(p.lo.z, v.z)};
        p.hi = {std::max(p.hi.x, v.x), std::max(p.hi.y, v.y), std::max(p.hi.z, v.z)};
    }

    // unreal draws the side from which cross(b-a, c-a) points away from the viewer
    void Tri(std::vector<Vec3>& pos, std::vector<int>& tris, int a, int b, int c, F3 n) const {
        const Vec3 &p = pos[a], &q = pos[b], &r = pos[c];
        const Vec3 u{q.x - p.x, q.y - p.y, q.z - p.z}, w{r.x - p.x, r.y - p.y, r.z - p.z};
        const double d = (u.y * w.z - u.z * w.y) * n.x - (u.z * w.x - u.x * w.z) * n.y + (u.x * w.y - u.y * w.x) * n.z;
        tris.push_back(a);
        if (d > 0) {
            tris.push_back(c);
            tris.push_back(b);
        } else {
            tris.push_back(b);
            tris.push_back(c);
        }
    }

    void SolidTri(Part& p, F3 a, F3 b, F3 c, F3 n, bool clip = false) {
        Solid& to = clip ? p.clip : p.solid;
        const int i = int(to.pos.size());
        for (F3 v : {a, b, c}) {
            to.pos.push_back(S.P(v));
            Grow(p, v);
        }
        Tri(to.pos, to.tris, i, i + 1, i + 2, n);
    }

    std::vector<F3> Polygon(const Face& f) const {
        std::vector<F3> p;
        for (int i = 0; i < f.edges; ++i) {
            const int e = surf_.at(size_t(f.firstEdge) + i);
            p.push_back(verts_.at(edges_.at(std::abs(e))[e < 0]));
        }
        return p;
    }

    void DrawModel(int model, int entity) {
        const BModel& bm = models_.at(model);
        for (int fi = bm.firstFace; fi < bm.firstFace + bm.faces; ++fi) {
            const Face& f = faces_.at(fi);
            if (f.texinfo < 0 || f.edges < 3) continue;
            const bool sky = !model && skyFaces_.count(uint32_t(fi));
            auto put = [&](F3 p) { return sky ? Sky(p) : p; };
            const TexInfo& ti = tex_.at(f.texinfo);
            if (ti.data < 0 || (ti.flags & (0x2 | 0x4 | 0x40 | 0x80 | 0x100 | 0x200))) continue;
            const Vmt& vmt = vmts_.at(ti.data);
            if (vmt.hidden) continue;
            auto poly = Polygon(f);
            F3 mid;
            for (F3 p : poly) mid = mid + p;
            mid = mid * (1.f / poly.size());
            const int part = sky ? SkyPart() : entity < 0 ? CellPart(mid) : S.entities[entity].part;
            Part& P = S.parts[part];
            F3 n;
            for (size_t i = 0; i < poly.size(); ++i) n = n + Cross(poly[(i + 1) % poly.size()] - mid, poly[i] - mid);
            n = Norm(n);  // corners run clockwise seen from the front
            {
                const F3 pn = planes_.at(f.plane).n;
                ++S.sides[f.side ? 1 : 0][Dot(n, pn) > 0];
            }
            Baked bk{};
            bk.face = fi;
            bk.batchPart = part;
            bk.W = f.size[0];
            bk.H = f.size[1];
            const bool lit = f.light >= 0 && !(ti.flags & 0x400) && f.styles[0] != 255 && bk.W >= 0 && bk.H >= 0 &&
                             bk.W < 256 && bk.H < 256 &&
                             size_t(f.light) + size_t(bk.W + 1) * (bk.H + 1) * 4 <= light_.size();
            const float luxel = 1 / std::max(1e-4f, Len({ti.lm[0][0], ti.lm[0][1], ti.lm[0][2]}));
            const auto [tw, th] = texSize_.at(ti.data);
            auto uv = [&](F3 p) {
                return F2{
                    (ti.tex[0][0] * p.x + ti.tex[0][1] * p.y + ti.tex[0][2] * p.z + ti.tex[0][3]) / std::max(1, tw),
                    (ti.tex[1][0] * p.x + ti.tex[1][1] * p.y + ti.tex[1][2] * p.z + ti.tex[1][3]) / std::max(1, th)};
            };
            auto lm = [&](F3 p) {
                return F2{Dot({ti.lm[0][0], ti.lm[0][1], ti.lm[0][2]}, p) + ti.lm[0][3] - f.mins[0],
                          Dot({ti.lm[1][0], ti.lm[1][1], ti.lm[1][2]}, p) + ti.lm[1][3] - f.mins[1]};
            };
            Material mat = FromVmt(vmt);
            if (lit) mat.page = 0;
            const float self = vmt.glow || vmt.self ? 1.f : lit ? 1.f : 0.25f;
            for (int i = 0; i < 3; ++i) mat.glow[i] = lit ? 1 : self * mat.tint[i];
            ++S.faces;
            std::vector<F3> pts;
            std::vector<F2> tuv, luv;
            std::vector<F3> nrm;
            std::vector<std::array<int, 3>> tris;
            if (f.disp >= 0) {
                const Disp& d = disps_.at(f.disp);
                if (d.power < 1 || d.power > 4 || poly.size() != 4) continue;
                const int N = 1 << d.power;
                int c0 = 0;
                for (int i = 1; i < 4; ++i)
                    if (Len(poly[i] - d.start) < Len(poly[c0] - d.start)) c0 = i;
                std::rotate(poly.begin(), poly.begin() + c0, poly.end());
                for (int i = 0; i < 4; ++i) bk.corner[i] = uv(poly[i]);
                bk.disp = f.disp;
                double blend = 0;
                for (int i = 0; i <= N; ++i)
                    for (int j = 0; j <= N; ++j) {
                        const float a = float(i) / N, b = float(j) / N;
                        const DispVert& v = dispVerts_.at(size_t(d.firstVert) + size_t(i) * (N + 1) + j);
                        const F3 l = poly[0] + (poly[1] - poly[0]) * a, r = poly[3] + (poly[2] - poly[3]) * a;
                        blend += v.alpha;
                        const F2 ul{bk.corner[0].u + (bk.corner[1].u - bk.corner[0].u) * a,
                                    bk.corner[0].v + (bk.corner[1].v - bk.corner[0].v) * a},
                            ur{bk.corner[3].u + (bk.corner[2].u - bk.corner[3].u) * a,
                               bk.corner[3].v + (bk.corner[2].v - bk.corner[3].v) * a};
                        pts.push_back(l + (r - l) * b + v.dir * v.dist);
                        tuv.push_back({ul.u + (ur.u - ul.u) * b, ul.v + (ur.v - ul.v) * b});
                        luv.push_back({b * bk.W, a * bk.H});
                    }
                nrm.assign(pts.size(), {});
                auto at = [&](int i, int j) { return i * (N + 1) + j; };
                for (int i = 0; i < N; ++i)
                    for (int j = 0; j < N; ++j)
                        for (auto t : (i + j) % 2 ? std::array{std::array{at(i, j), at(i + 1, j), at(i, j + 1)},
                                                               std::array{at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)}}
                                                  : std::array{std::array{at(i, j), at(i + 1, j), at(i + 1, j + 1)},
                                                               std::array{at(i, j), at(i + 1, j + 1), at(i, j + 1)}}) {
                            F3 tn = Cross(pts[t[1]] - pts[t[0]], pts[t[2]] - pts[t[0]]);
                            if (Dot(tn, n) < 0) tn = tn * -1;
                            for (int q : t) nrm[q] = nrm[q] + tn;
                            tris.push_back(t);
                            if (!sky) SolidTri(P, pts[t[0]], pts[t[1]], pts[t[2]], Norm(tn));
                        }
                for (auto& q : nrm) q = Norm(q);
                if (!vmt.base2.empty() && blend / pts.size() > 127) {
                    Material two = FromVmt(vmt, true);
                    mat.texture = two.texture;
                }
            } else {
                // face plane back to texture coordinates, so the baker can look up each light texel
                const F3 a{ti.lm[0][0], ti.lm[0][1], ti.lm[0][2]}, b{ti.lm[1][0], ti.lm[1][1], ti.lm[1][2]};
                const float det = Dot(a, Cross(b, n));
                const F3 ia = Cross(b, n) * (1 / det), ib = Cross(n, a) * (1 / det);
                const F2 l0 = lm(poly[0]);
                for (int k = 0; k < 2; ++k) {
                    const F3 tv{ti.tex[k][0], ti.tex[k][1], ti.tex[k][2]};
                    const float div = 1.f / std::max(1, k ? th : tw);
                    const float su = Dot(tv, ia) * div, sv = Dot(tv, ib) * div, t0 = k ? uv(poly[0]).v : uv(poly[0]).u;
                    bk.solve[k][0] = std::abs(det) > 1e-9f ? su : 0;
                    bk.solve[k][1] = std::abs(det) > 1e-9f ? sv : 0;
                    bk.solve[k][2] = t0 - bk.solve[k][0] * l0.u - bk.solve[k][1] * l0.v;
                }
                for (F3 p : poly) {
                    pts.push_back(p);
                    tuv.push_back(uv(p));
                    luv.push_back(lm(p));
                    nrm.push_back(n);
                }
                for (int i = 2; i < int(poly.size()); ++i) tris.push_back({0, i - 1, i});
            }
            if (!sky && entity < 0 && !S.sees.empty()) {
                for (int c : faceIn_[fi]) Mark(c, P.in);
                if (faceIn_[fi].empty()) {
                    F3 lo = pts[0], hi = lo;
                    for (F3 p : pts) {
                        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
                        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
                    }
                    ClustersIn(lo, hi, P.in);
                }
            }
            // near zero, large offsets lose precision
            const float ou = std::floor(tuv[0].u), ov = std::floor(tuv[0].v);
            const int id = MaterialId(mat);
            Batch& bt = BatchFor(P, id);
            const int first = int(bt.pos.size());
            for (size_t i = 0; i < pts.size(); ++i) {
                bt.pos.push_back(S.P(put(pts[i])));
                bt.normal.push_back({nrm[i].x, -nrm[i].y, nrm[i].z});
                bt.uv.push_back({tuv[i].u - ou, tuv[i].v - ov});
                bt.uv2.push_back({luv[i].u, luv[i].v});
                Grow(P, put(pts[i]));
            }
            for (auto& t : tris) Tri(bt.pos, bt.tris, first + t[0], first + t[1], first + t[2], n);
            if (mat.water && entity < 0 && n.z > 0.7f) {  // many lakes have no bottom, their murk hid it
                Material mud;
                std::copy_n(mat.tint, 3, mud.tint);
                Batch& low = BatchFor(P, MaterialId(mud));
                const F3 down{0, 0, WaterDepth(poly, mid, vmt.murk) + 4};
                const int from = int(low.pos.size());
                for (size_t i = 0; i < pts.size(); ++i) {
                    low.pos.push_back(S.P(put(pts[i] - down)));
                    low.normal.push_back({n.x, -n.y, n.z});
                    low.uv.push_back({});
                    low.uv2.push_back({});
                    Grow(P, put(pts[i] - down));
                }
                for (auto& t : tris) Tri(low.pos, low.tris, from + t[0], from + t[1], from + t[2], n);
            }
            if (lit) {
                bk.batch = int(&bt - P.batches.data());
                bk.corner0 = first;
                bk.x = luxel > 0 ? 1 : 0;
                luxels_.push_back(luxel);
                count_.push_back(int(pts.size()));
                baked_.push_back(bk);
            }
        }
    }

    std::set<int> BrushesOf(int model) const {
        std::vector<int> todo{models_.at(model).head};
        std::set<int> use;
        for (size_t guard = 0; !todo.empty() && guard < 1000000; ++guard) {
            const int i = todo.back();
            todo.pop_back();
            if (i >= 0) {
                const Node& n = nodes_.at(i);
                todo.push_back(n.kids[0]);
                todo.push_back(n.kids[1]);
            } else {
                const Leaf& l = leafs_.at(~i);
                if (!model && skyArea_ > 0 && l.area() == skyArea_) continue;
                for (uint32_t k = 0; k < l.brushes; ++k) use.insert(leafBrushes_.at(l.firstBrush + size_t(k)));
            }
        }
        return use;
    }

    void Hulls(int model, Part& p) {
        for (int bi : BrushesOf(model)) {
            const Brush& br = brushes_.at(bi);
            std::vector<Plane> pl;
            for (int s = 0; s < br.sides && s < 512; ++s) {
                const BPlane& q = planes_.at(sides_.at(size_t(br.first) + s).plane);
                pl.push_back({q.n, q.d});
            }
            if (!pl.empty()) p.hulls.push_back(std::move(pl));
        }
    }

    void SolidModel(int model, Part& P, int entity) {
        const std::set<int> use = BrushesOf(model);
        const int kSolid = 1 | 2 | 8 | 0x10000 | 0x4000;
        for (int bi : use) {
            const Brush& br = brushes_.at(bi);
            const bool ladder = br.contents & 0x20000000;
            if (!(br.contents & kSolid) && !ladder) continue;
            std::vector<Plane> pl;
            for (int s = 0; s < br.sides; ++s) {
                const Side& sd = sides_.at(size_t(br.first) + s);
                if (sd.bevel & 0xff) continue;
                const BPlane& p = planes_.at(sd.plane);
                pl.push_back({p.n, p.d});
            }
            if (pl.size() > 512) throw Error("damaged map");
            std::vector<std::vector<F3>> polys;
            for (size_t s = 0; s < pl.size(); ++s) {
                const F3 n = pl[s].n, up = std::abs(n.z) > 0.7f ? F3{1, 0, 0} : F3{0, 0, 1}, u = Norm(Cross(up, n)),
                         v = Cross(n, u), o = n * pl[s].d;
                const float R = 70000;
                std::vector<F3> q{o + u * R + v * R, o - u * R + v * R, o - u * R - v * R, o + u * R - v * R};
                for (size_t c = 0; c < pl.size() && !q.empty(); ++c)
                    if (c != s) {
                        std::vector<F3> r;
                        for (size_t i = 0; i < q.size(); ++i) {
                            const F3 a = q[i], b = q[(i + 1) % q.size()];
                            const float da = Dot(a, pl[c].n) - pl[c].d, db = Dot(b, pl[c].n) - pl[c].d;
                            if (da <= 0.01f) r.push_back(a);
                            if ((da > 0.01f) != (db > 0.01f) && da != db)
                                r.push_back(a + (b - a) * ((da - 0.01f) / (da - db)));
                        }
                        q = std::move(r);
                    }
                if (q.size() > 2)
                    polys.push_back(std::move(q));
                else
                    polys.push_back({});
            }
            if (ladder) {
                Ladder l{pl, {1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
                for (auto& q : polys)
                    for (F3 v : q) {
                        l.lo = {std::min(l.lo.x, v.x), std::min(l.lo.y, v.y), std::min(l.lo.z, v.z)};
                        l.hi = {std::max(l.hi.x, v.x), std::max(l.hi.y, v.y), std::max(l.hi.z, v.z)};
                    }
                if (l.lo.x < 1e8f && entity < 0) S.ladders.push_back(std::move(l));
                if (!(br.contents & kSolid)) continue;
            }
            for (size_t s = 0; s < polys.size(); ++s)
                for (size_t i = 2; i < polys[s].size(); ++i)
                    SolidTri(P, polys[s][0], polys[s][i - 1], polys[s][i], pl[s].n, !(br.contents & kSolid & ~0x10000));
        }
    }

    void World() {
        DrawModel(0, -1);
        S.parts.emplace_back();
        const size_t k = S.parts.size() - 1;
        Part tmp;
        SolidModel(0, tmp, -1);
        S.parts[k] = std::move(tmp);
    }

    const Model* GetModel(const std::string& n) {
        const auto [it, fresh] = modelCache_.try_emplace(n);
        if (fresh) {
            it->second = LoadModel(fs, n);
            if (!it->second) Missing(n);
        }
        return it->second ? &*it->second : nullptr;
    }

    const Vmt& GetVmt(const std::string& n) {
        const auto [it, fresh] = vmtCache_.try_emplace(n);
        if (fresh) it->second = LoadVmt(fs, n);
        return it->second;
    }

    static F3 Rgbe(View v, size_t o) {
        const float e = std::ldexp(1.f / 255, std::clamp<int>(v.at<int8_t>(o + 3), -40, 20));
        return F3{v.at<uint8_t>(o) * e, v.at<uint8_t>(o + 1) * e, v.at<uint8_t>(o + 2) * e};
    }

    F3 Ambient(F3 at) {
        if (!ambReady_) {
            ambReady_ = true;
            for (const bool hdr : {hdr_, !hdr_})
                if (amb_.empty()) {
                    amb_ = Lump(hdr ? 55 : 56);
                    ambIx_ = Pairs(hdr ? 51 : 52);
                }
        }
        for (float up : {8.f, 24.f, 48.f, 0.f}) {
            const int l = LeafAt(at + F3{0, 0, up});
            if (l < 0 || l >= int(std::min(ambIx_.size(), leafs_.size())) || (leafs_[l].contents & 1)) continue;
            const auto [n, first] = ambIx_[l];
            const View v(amb_);
            F3 sum;
            int c = 0;
            for (uint32_t s = 0; s < n && s < 16; ++s)
                for (int k = 0; k < 6; ++k, ++c) sum = sum + Rgbe(v, (size_t(first) + s) * 28 + k * 4);
            if (c) return sum * (255.f / c);
        }  // the file stores these 255 times smaller than the light on walls
        return {0.05f, 0.05f, 0.05f};
    }

    // end: the solid leaf it hits
    bool Open(F3 a, F3 b, int* end = nullptr) const {
        struct Seg {
            int node;
            F3 a, b;
        };

        std::vector<Seg> todo{{models_[0].head, a, b}};
        for (int guard = 0; !todo.empty() && guard < 20000; ++guard) {
            Seg s = todo.back();
            todo.pop_back();
            if (s.node < 0) {
                const Leaf& l = leafs_.at(~s.node);
                if (l.contents & 1) {
                    if (end) *end = ~s.node;
                    return false;
                }
                continue;
            }
            const Node& n = nodes_.at(s.node);
            const BPlane& q = planes_.at(n.plane);
            const float da = Dot(s.a, q.n) - q.d, db = Dot(s.b, q.n) - q.d;
            if (da >= 0 && db >= 0) {
                todo.push_back({n.kids[0], s.a, s.b});
                continue;
            }
            if (da < 0 && db < 0) {
                todo.push_back({n.kids[1], s.a, s.b});
                continue;
            }
            const F3 m = s.a + (s.b - s.a) * (da / (da - db));
            todo.push_back({n.kids[da >= 0], m, s.b});
            todo.push_back({n.kids[da < 0], s.a, m});
        }
        return true;
    }

    bool SkyWall(int leaf) const {
        const Leaf& l = leafs_[leaf];
        for (uint32_t k = 0; k < l.brushes; ++k) {
            const Brush& br = brushes_.at(leafBrushes_.at(l.firstBrush + size_t(k)));
            for (int s = 0; s < br.sides; ++s)
                if (const int t = sides_.at(size_t(br.first) + s).texinfo;
                    t >= 0 && t < int(tex_.size()) && (tex_[t].flags & 6))
                    return true;
        }
        return false;
    }

    // cs:go's compiler puts a shadow offset after the direction (version 1), and so does strata's (2)
    std::vector<Lamp> Lamps(int lump) const {
        if (const auto v = b_.at<uint32_t>(8 + 16 * size_t(lump) + 8); v != 1 && !(v == 2 && b_.at<int32_t>(4) == 25))
            return L<Lamp>(lump);
        const Bytes l = Lump(lump);
        std::vector<Lamp> out(l.size() / 100);
        for (size_t i = 0; i < out.size(); ++i) {
            memcpy(&out[i], l.data() + i * 100, 36);
            memcpy(reinterpret_cast<char*>(&out[i]) + 36, l.data() + i * 100 + 48, sizeof(Lamp) - 36);
        }
        return out;
    }

    // ambient plus the map's lamps and sun, as source does for props
    F3 LightAt(F3 at) {
        if (!lampsReady_) {
            lampsReady_ = true;
            lamps_ = Lamps(hdr_ ? 54 : 15);
            if (lamps_.empty()) lamps_ = Lamps(hdr_ ? 15 : 54);
        }
        F3 sum = Ambient(at);
        for (const Lamp& w : lamps_) {
            if (w.type > 3 || w.style) continue;
            F3 d = w.origin - at;
            const float dist = std::max(8.f, Len(d));
            d = d * (1 / dist);
            float k = 0;
            if (w.type == 3) {
                int end = -1;
                Open(at, at - w.normal * 40000, &end);
                if (end < 0 || !SkyWall(end)) continue;
                sum = sum + w.color * 0.25f;
                continue;
            }
            const float facing = -Dot(d, w.normal);
            if (w.type == 0)
                k = std::max(0.f, facing) / (dist * dist);
            else {
                const float a = w.c + w.l * dist + w.q * dist * dist;
                k = a > 0 ? 1 / a : 0;
                if (w.type == 2)
                    k *= facing <= w.stop2  ? 0
                         : facing >= w.stop ? facing
                                            : facing * (facing - w.stop2) / std::max(1e-3f, w.stop - w.stop2);
            }
            if (w.radius > 0 && dist > w.radius) continue;
            const F3 c = w.color * (k * 0.3f);
            if (std::max({c.x, c.y, c.z}) < 0.003f || !std::isfinite(c.x + c.y + c.z) || !Open(at, at + d * (dist - 2)))
                continue;
            sum = sum + c;
        }
        return {std::min(sum.x, 3.f), std::min(sum.y, 3.f), std::min(sum.z, 3.f)};
    }

    F3 PropLight(const Model& m, const std::array<F3, 3>& ax, F3 org) {
        const F3 c = org + Turn(ax, (m.lo + m.hi) * 0.5f);
        const int l = LeafAt(c);
        return LightAt(l >= 0 && l < int(leafs_.size()) && !(leafs_[l].contents & 1) ? c : org + F3{0, 0, 8});
    }

    template <class Sub>
    void Place(Part& P, const Sub& s, const std::vector<int>& tris, const Material& mat, const std::array<F3, 3>& ax,
               F3 org, float size) {
        Batch& bt = BatchFor(P, MaterialId(mat));
        std::vector<int> at(s.v.size(), -1);
        for (int i : tris) {
            if (at[i] >= 0) continue;
            at[i] = int(bt.pos.size());
            const auto& w = s.v[i];
            const F3 p = org + Turn(ax, w.pos * size), n = Turn(ax, w.normal);
            bt.pos.push_back(S.P(p));
            bt.normal.push_back({n.x, -n.y, n.z});
            bt.uv.push_back({w.uv.u, w.uv.v});
            bt.uv2.push_back({0, 0});
            Grow(P, p);
        }
        for (size_t i = 0; i + 2 < tris.size(); i += 3)
            Tri(bt.pos, bt.tris, at[tris[i]], at[tris[i + 1]], at[tris[i + 2]],
                Turn(ax, s.v[tris[i]].normal + s.v[tris[i + 1]].normal + s.v[tris[i + 2]].normal));
    }

    void AddModel(const Model& m, int skin, Part& P, const std::array<F3, 3>& ax, F3 org, float size, F3 light,
                  bool solid, bool box) {
        // similar brightness shares a material, which keeps the number of draws down
        const float lum = std::max({light.x, light.y, light.z, 0.004f}),
                    q = std::exp2(std::round(std::log2(lum) * 2) / 2);
        const F3 lc{std::round(light.x / lum * 6) / 6 * q, std::round(light.y / lum * 6) / 6 * q,
                    std::round(light.z / lum * 6) / 6 * q};
        for (auto& s : m.subs) {
            int slot = s.slot;
            if (skin >= 0 && skin < int(m.skins.size()) && slot < int(m.skins[skin].size())) slot = m.skins[skin][slot];
            if (slot >= int(m.materials.size())) continue;
            const Vmt& v = GetVmt(m.materials[slot]);
            if (v.hidden) continue;
            Material mat = FromVmt(v);
            const float by[3] = {lc.x, lc.y, lc.z};
            for (int k = 0; k < 3; ++k) mat.glow[k] = (v.glow ? 1 : by[k]) * mat.tint[k];
            auto uv = [&](size_t i) { return F2{s.v[s.tris[i]].uv.u, s.v[s.tris[i]].uv.v}; };
            // only the triangles that shine need a texture of their own
            const Shine* own = v.self && !(v.mask && v.selfMask.empty()) ? ShineOf(v) : nullptr;
            std::vector<int> plain, shiny;
            for (size_t i = 0; i + 2 < s.tris.size(); i += 3) {
                auto& to = own && Shines(*own, uv(i), uv(i + 1), uv(i + 2)) ? shiny : plain;
                to.insert(to.end(), &s.tris[i], &s.tris[i] + 3);
            }
            if (!shiny.empty()) {
                Material lit = mat;
                float top = 1;
                if (const int t = LitTexture(v, *own, lc, top); t >= 0) {
                    lit.shine = t;
                    for (int k = 0; k < 3; ++k) lit.glow[k] = top * mat.tint[k];
                }
                Place(P, s, shiny, lit, ax, org, size);
            }
            if (!plain.empty()) Place(P, s, plain, mat, ax, org, size);
        }
        if (!solid) return;
        auto at = [&](F3 p) { return org + Turn(ax, p * size); };
        if (box) {
            const F3 l = m.lo, h = m.hi;
            const F3 c[8] = {{l.x, l.y, l.z}, {h.x, l.y, l.z}, {l.x, h.y, l.z}, {h.x, h.y, l.z},
                             {l.x, l.y, h.z}, {h.x, l.y, h.z}, {l.x, h.y, h.z}, {h.x, h.y, h.z}};
            static const int f[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4},
                                        {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
            static const F3 n[6] = {{0, 0, -1}, {0, 0, 1}, {0, -1, 0}, {0, 1, 0}, {-1, 0, 0}, {1, 0, 0}};
            for (int i = 0; i < 6; ++i) {
                SolidTri(P, at(c[f[i][0]]), at(c[f[i][1]]), at(c[f[i][2]]), Turn(ax, n[i]));
                SolidTri(P, at(c[f[i][0]]), at(c[f[i][2]]), at(c[f[i][3]]), Turn(ax, n[i]));
            }
        } else
            for (size_t i = 0; i + 2 < m.hull.size(); i += 3)
                SolidTri(P, at(m.hull[i]), at(m.hull[i + 1]), at(m.hull[i + 2]),
                         Turn(ax, Cross(m.hull[i + 1] - m.hull[i], m.hull[i + 2] - m.hull[i])));
    }

    void Props() {
        const size_t g = b_.at<uint32_t>(8 + 16 * 35);
        const int n = b_.at<int32_t>(g);
        for (int i = 0; i < n && i < 64; ++i) {
            const size_t h = g + 4 + 16 * size_t(i);
            if (b_.at<uint32_t>(h) != 0x73707270) continue;
            const int ver = b_.at<uint16_t>(h + 6);
            if (ver < 4 || ver > 11) return;
            const size_t at = b_.at<uint32_t>(h + 8);
            // the stored length is the unpacked one, so for a packed lump take everything up to the next
            const Bytes raw = Unpack(b_.sub(at, b_.at<uint32_t>(at) == 0x414d5a4c ? 17 + size_t(b_.at<uint32_t>(at + 8))
                                                                                  : size_t(b_.at<uint32_t>(h + 12))));
            const View v(raw);
            size_t o = 4;
            std::vector<std::string> names;
            for (int k = v.at<int32_t>(0); k-- > 0; o += 128) names.push_back(Low(v.str(o, 128)));
            o += 4 + 2 * size_t(v.at<uint32_t>(o));
            const int count = v.at<int32_t>(o);
            o += 4;
            if (count <= 0) return;
            const size_t size = (v.n - o) / count;
            if (size < 56) return;
            for (int k = 0; k < count; ++k, o += size) {
                const F3 org = v.at<F3>(o);
                const F3 a = v.at<F3>(o + 12);
                const Model* m = GetModel(names.at(v.at<uint16_t>(o + 24)));
                if (!m) continue;
                const bool sky = InSky(org);
                const auto ax = Axes({a.x, a.y, a.z});
                F3 light = PropLight(*m, ax, org);
                if (auto vhv = fs.Read("sp_" + std::to_string(k) + ".vhv")) try {
                        const View w(*vhv);
                        F3 sum;
                        int c = 0;
                        if (w.at<int32_t>(12) == 4)
                            for (int q = 0; q < w.at<int32_t>(20) && q < 256; ++q)
                                if (w.at<uint32_t>(40 + 28 * size_t(q)) == 0)
                                    for (uint32_t z = 0; z < w.at<uint32_t>(44 + 28 * size_t(q)); ++z, ++c) {
                                        const size_t p = w.at<uint32_t>(48 + 28 * size_t(q)) + 4 * size_t(z);
                                        auto l = [&](int ch) { return std::pow(w.at<uint8_t>(p + ch) / 127.5f, 2.2f); };
                                        sum = sum + F3{l(2), l(1), l(0)};
                                    }
                        if (c) light = sum * (1.f / c);
                    } catch (const std::exception&) {}
                if (sky) {
                    AddModel(*m, v.at<int32_t>(o + 32), S.parts[SkyPart()], ax, Sky(org), skyScale_, light, false,
                             false);
                    ++S.props;
                    continue;
                }
                const int solid = v.at<uint8_t>(o + 30);
                Part& p = S.parts[CellPart(org)];
                std::vector<size_t> had;
                for (auto& b : p.batches) had.push_back(b.pos.size());
                AddModel(*m, v.at<int32_t>(o + 32), p, ax, org, 1, light, solid != 0, solid == 2);
                F3 lo = org, hi = org;
                for (size_t z = 0; z < p.batches.size(); ++z)
                    for (size_t q = z < had.size() ? had[z] : 0; q < p.batches[z].pos.size(); ++q) {
                        const Vec3& c = p.batches[z].pos[q];
                        const F3 u{float(c.x / S.scale), float(-c.y / S.scale), float(c.z / S.scale)};
                        lo = {std::min(lo.x, u.x), std::min(lo.y, u.y), std::min(lo.z, u.z)};
                        hi = {std::max(hi.x, u.x), std::max(hi.y, u.y), std::max(hi.z, u.z)};
                    }
                if (!S.sees.empty()) ClustersIn(lo, hi, p.in);
                ++S.props;
            }
            return;
        }
    }

    void EntityModels() {
        for (size_t i = 0; i < S.entities.size(); ++i) {
            Entity& e = S.entities[i];
            std::string m = Low(e.Get("model"));
            const std::string& c = e.cls;
            Part p;
            p.entity = int(i);
            if (m.size() > 1 && m[0] == '*') {
                const int id = atoi(m.c_str() + 1);
                if (id <= 0 || id >= int(models_.size())) continue;
                e.brush = true;
                const BModel& bm = models_[id];
                p.lo = bm.lo;
                p.hi = bm.hi;
                p.sky = InSky(e.origin + (bm.lo + bm.hi) * 0.5f);
                Hulls(id, p);
                e.part = int(S.parts.size());
                S.parts.push_back(p);
                e.health = e.Num("health");
                if (c.starts_with("func_breakable") || c == "func_physbox") {
                    static const char* made[] = {"glass",    "wood",  "metal", "flesh",   "concrete",
                                                 "concrete", "metal", "glass", "concrete"};
                    e.stuff = made[std::clamp(int(e.Num("material")), 0, 8)];
                    if (c == "func_breakable_surf") e.stuff = e.Num("surfacetype") == 1 ? "concrete" : "glass";
                }
                const bool volume =
                    c.starts_with("trigger_") || c.starts_with("func_zombie") || c.starts_with("func_nav") ||
                    c.starts_with("func_no_") || c.starts_with("func_dust") || c.starts_with("func_smoke") ||
                    c.starts_with("func_areaportal") || c.starts_with("func_nmrih") || c == "func_clip_vphysics" ||
                    c == "func_ff_blocker" || c == "func_occluder" || c == "func_bomb_target" || c == "func_buyzone" ||
                    c == "func_hostage_rescue" || c.starts_with("env_") || c == "func_precipitation";
                if (volume) continue;
                DrawModel(id, int(i));
                if (!S.parts[e.part].sky && c != "func_illusionary" && !(c == "func_brush" && e.Num("solidity") == 1))
                    SolidModel(id, S.parts[e.part], int(i));
                continue;
            }
            if (c == "nmrih_health_station") m = "models/survival/item_playersupplies.mdl";
            if (c == "nmrih_safezone_supply") m = "models/survival/item_safezonerepairbox.mdl";
            const bool prop = c.starts_with("prop_") || c.starts_with("nmrih_"),
                       item = c.starts_with("item_") || c.starts_with("tool_") || c.starts_with("fa_") ||
                              c.starts_with("me_") || c.starts_with("exp_") || c.starts_with("bow_") ||
                              c.starts_with("ammobox");
            if (!prop && !item) continue;
            if (!m.ends_with(".mdl")) {
                if (!item) continue;
                m = fs.Find("w_" + c + ".mdl");
                if (m.empty()) m = fs.Find("w_" + c.substr(c.find('_') + 1) + ".mdl");
                if (m.empty()) continue;
            }
            const Model* md = GetModel(m);
            if (!md) continue;
            const bool sky = InSky(e.origin);
            p.sky = sky;
            const float size = std::clamp(e.Num("modelscale", 1), 0.05f, 20.f);
            const int solid = int(e.Num("solid", 6));
            AddModel(*md, int(e.Num("skin")), p, Axes({}), {}, size, PropLight(*md, Axes(e.angles), e.origin),
                     prop && solid != 0 && !sky, solid == 2);
            if (prop && !sky) {
                e.health = e.Num("health");
                if (e.health <= 0 && c.starts_with("prop_physics")) e.health = PropHealth(*md);
                e.stuff = Stuff(md->surface);
            }
            e.part = int(S.parts.size());
            S.parts.push_back(std::move(p));
        }
    }

    static float TexelsPerLuxel(const Baked& b, const Texture& t) {
        if (b.disp < 0)
            return std::max(std::hypot(b.solve[0][0], b.solve[1][0] * t.h / t.w),
                            std::hypot(b.solve[0][1], b.solve[1][1] * t.h / t.w)) *
                   t.w;
        auto side = [&](F2 p, F2 q, int n) { return std::hypot(p.u - q.u, p.v - q.v) / std::max(1, n); };
        return std::max(side(b.corner[1], b.corner[0], b.H), side(b.corner[3], b.corner[0], b.W)) * t.w;
    }

    void Bake() {
        const int page = 8192, pad = 4, levels = 4;
        double density = 0.25;
        std::vector<float> finest(baked_.size());  // beyond this there's nothing more to see
        std::vector<int> order(baked_.size());
        std::vector<int> heights;
        int pages = 0;
        for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
        for (auto& b : baked_) {
            const Face& f = faces_[b.face];
            float top = 0;
            for (int k = 0; k < (b.W + 1) * (b.H + 1); ++k) {
                const F3 l = Rgbe(View(light_), size_t(f.light) + size_t(k) * 4);
                top = std::max({top, l.x, l.y, l.z});
            }
            if (const Vmt& v = vmts_[tex_[f.texinfo].data]; v.glow || v.self) top = std::max(top, v.glow ? 2 : ShineTop(v));
            b.group = 0;
            while (b.group < 4 && top * 0.6f <= kRange[b.group + 1]) ++b.group;
            const int t = TextureId(vmts_[tex_[f.texinfo].data].base);
            finest[&b - baked_.data()] = t < 0 ? 1 : TexelsPerLuxel(b, S.textures[t]);
        }
        std::vector<float> share(baked_.size(), 1);
        for (F3& e : eyes) {
            const auto p = S.P(e);
            e = {float(p.x), float(p.y), float(p.z)};
        }
        if (!eyes.empty()) Parallel(int(baked_.size()), [&](int i) {
            const Baked& b = baked_[i];
            const auto& pos = S.parts[b.batchPart].batches[b.batch].pos;
            F3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
            for (int k = b.corner0; k < b.corner0 + count_[i]; ++k) {
                lo = {std::min(lo.x, float(pos[k].x)), std::min(lo.y, float(pos[k].y)), std::min(lo.z, float(pos[k].z))};
                hi = {std::max(hi.x, float(pos[k].x)), std::max(hi.y, float(pos[k].y)), std::max(hi.z, float(pos[k].z))};
            }
            float best = 1e12f;
            for (const F3& e : eyes) {
                const F3 d{std::max({lo.x - e.x, e.x - hi.x, 0.f}), std::max({lo.y - e.y, e.y - hi.y, 0.f}),
                           std::max({lo.z - e.z, e.z - hi.z, 0.f})};
                best = std::min(best, Dot(d, d));
            }
            share[i] = std::clamp(200 * float(S.scale) / std::sqrt(std::max(best, 1.f)), 0.2f, 1.f);
        });
        std::vector<int> group;  // of each page
        for (;; density *= 1.1) {
            for (size_t i = 0; i < baked_.size(); ++i) {
                Baked& b = baked_[i];
                b.k = std::clamp(int(std::lround(std::min(luxels_[i] / density, double(finest[i])) * share[i])), 1, 128);
                b.k = std::min(b.k, std::max(1, 4000 / std::max({b.W, b.H, 1})));
                b.w = (b.W * b.k + 1 + 2 * pad + 31) & ~31;
                b.h = (b.H * b.k + 1 + 2 * pad + 31) & ~31;
            }
            std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
                return std::pair(baked_[a].group, -baked_[a].h) < std::pair(baked_[b].group, -baked_[b].h);
            });
            int x = 0, y = 0, row = 0;
            size_t area = 0;
            heights.clear();
            group.clear();
            for (int i : order) {
                Baked& b = baked_[i];
                if (x + b.w > page) {
                    x = 0;
                    y += row;
                    row = 0;
                }
                if (group.empty() || group.back() != b.group || y + b.h > page) {
                    group.push_back(b.group);
                    heights.push_back(0);
                    x = y = row = 0;
                }
                b.x = x;
                b.y = y;
                b.page = int(group.size()) - 1;
                x += b.w;
                row = std::max(row, b.h);
                heights.back() = std::min(page, (y + row + 63) & ~63);
            }
            for (int h : heights) area += size_t(h) * page;
            pages = int(group.size());
            if (area <= texels || density > 40) break;
        }
        for (int i = 0; i < pages; ++i) {
            Texture t;
            t.w = page;
            t.h = heights[i];
            S.pageRange.push_back(kRange[group[i]]);
            t.format = DXT1;
            for (int m = 0; m < levels; ++m) t.mips.emplace_back(MipSize(DXT1, t.w >> m, t.h >> m));
            S.pages.push_back(std::move(t));
        }
        // at about the resolution of the pages
        std::map<std::pair<int, int>, Pixels> cache;
        auto wanted = [&](const Baked& b, int tex) {
            const Texture& t = S.textures[tex];
            const float du = TexelsPerLuxel(b, t) / b.k;
            return std::clamp(int(std::floor(std::log2(std::max(1.f, du)) + 0.3f)), 0, int(t.mips.size()) - 1);
        };

        struct Job {
            const Pixels *a = nullptr, *b = nullptr;
        };

        std::vector<Job> jobs(baked_.size());
        for (size_t i = 0; i < baked_.size(); ++i) {
            const Vmt& v = vmts_[tex_[faces_[baked_[i].face].texinfo].data];
            auto get = [&](const std::string& n) -> const Pixels* {
                const int t = TextureId(n);
                if (t < 0) return nullptr;
                const int m = wanted(baked_[i], t);
                return &cache[{t, m}];
            };
            jobs[i].a = get(v.base);
            if (baked_[i].disp >= 0 && !v.base2.empty()) jobs[i].b = get(v.base2);
        }
        std::vector<std::pair<const std::pair<int, int>, Pixels>*> open;
        for (auto& c : cache) open.push_back(&c);
        Parallel(int(open.size()),
                 [&](int i) { open[i]->second = Decode(S.textures[open[i]->first.first], open[i]->first.second); });
        auto sample = [](const Pixels* p, float u, float v) {
            if (!p) return _mm_set_ps(1, 0.1f, 0.1f, 0.1f);
            u = u * p->w - 0.5f;
            v = v * p->h - 0.5f;
            const float fu = std::floor(u), fv = std::floor(v);
            auto wrap = [](float f, int n) {
                const float r = f - std::floor(f / n) * n;
                return r >= 0 && r < n ? int(r) : 0;
            };
            const int x0 = wrap(fu, p->w), y0 = wrap(fv, p->h), x1 = x0 + 1 == p->w ? 0 : x0 + 1,
                      y1 = y0 + 1 == p->h ? 0 : y0 + 1;
            const uint32_t *top = &p->px[size_t(y0) * p->w], *low = &p->px[size_t(y1) * p->w];
            const __m128 a = _mm_set1_ps(u - fu), b = _mm_set1_ps(v - fv);
            return Mix(Mix(Linear(top[x0]), Linear(top[x1]), a), Mix(Linear(low[x0]), Linear(low[x1]), a), b);
        };
        const View lv(light_);
        Parallel(int(baked_.size()), [&](int i) {
            const Baked& b = baked_[i];
            const Face& f = faces_[b.face];
            const Vmt& vm = vmts_[tex_[f.texinfo].data];
            std::vector<__m128> lux(size_t(b.W + 1) * (b.H + 1));
            for (size_t k = 0; k < lux.size(); ++k) {
                const F3 l = Rgbe(lv, size_t(f.light) + k * 4);
                lux[k] = _mm_set_ps(0, l.z, l.y, l.x);
            }
            const __m128 scale = _mm_mul_ps(_mm_set_ps(0, vm.tint[2], vm.tint[1], vm.tint[0]), _mm_set1_ps(1 / kRange[b.group])),
                         self = _mm_set_ps(0, vm.selfTint[2], vm.selfTint[1], vm.selfTint[0]);
            Texture& pg = S.pages[b.page];
            constexpr int rows = 1 << (levels + 1);  // four of the smallest mip
            std::vector<__m128> out(size_t(b.w) * rows);
            for (int from = 0; from < b.h; from += rows) {
                for (int y = 0; y < rows; ++y) {
                    const float t = float(from + y - pad) / b.k, ct = std::clamp(t, 0.f, float(b.H));
                    const int t0 = std::min(int(ct), std::max(0, b.H - 1)), t1 = std::min(t0 + 1, b.H);
                    const __m128 *up = &lux[size_t(t0) * (b.W + 1)], *down = &lux[size_t(t1) * (b.W + 1)],
                                 ft = _mm_set1_ps(ct - t0);
                    for (int x = 0; x < b.w; ++x) {
                        const float s = float(x - pad) / b.k, cs = std::clamp(s, 0.f, float(b.W));
                        const int s0 = std::min(int(cs), std::max(0, b.W - 1)), s1 = std::min(s0 + 1, b.W);
                        const __m128 fs1 = _mm_set1_ps(cs - s0);
                        __m128 l = Mix(Mix(up[s0], up[s1], fs1), Mix(down[s0], down[s1], fs1), ft), a;
                        if (b.disp < 0)
                            a = sample(jobs[i].a, b.solve[0][0] * s + b.solve[0][1] * t + b.solve[0][2],
                                       b.solve[1][0] * s + b.solve[1][1] * t + b.solve[1][2]);
                        else {
                            const float p = b.W ? cs / b.W : 0, q = b.H ? ct / b.H : 0;
                            const F2 ul{b.corner[0].u + (b.corner[1].u - b.corner[0].u) * q,
                                        b.corner[0].v + (b.corner[1].v - b.corner[0].v) * q},
                                ur{b.corner[3].u + (b.corner[2].u - b.corner[3].u) * q,
                                   b.corner[3].v + (b.corner[2].v - b.corner[3].v) * q};
                            const float u = ul.u + (ur.u - ul.u) * p, v = ul.v + (ur.v - ul.v) * p;
                            a = sample(jobs[i].a, u, v);
                            if (jobs[i].b) {
                                const Disp& d = disps_[b.disp];
                                const int N = 1 << d.power;
                                const float gx = p * N, gy = q * N;
                                const int x0 = std::min(int(gx), N - 1), y0 = std::min(int(gy), N - 1);
                                auto A = [&](int xx, int yy) {
                                    return dispVerts_[size_t(d.firstVert) + size_t(yy) * (N + 1) + xx].alpha / 255;
                                };
                                const float w = std::clamp(
                                    (A(x0, y0) * (1 - gx + x0) + A(x0 + 1, y0) * (gx - x0)) * (1 - gy + y0) +
                                        (A(x0, y0 + 1) * (1 - gx + x0) + A(x0 + 1, y0 + 1) * (gx - x0)) * (gy - y0),
                                    0.f, 1.f);
                                a = Mix(a, sample(jobs[i].b, u, v), _mm_set1_ps(w));
                            }
                        }
                        if (vm.glow) l = _mm_max_ps(l, _mm_set1_ps(1));
                        if (vm.self) l = Mix(l, self, _mm_shuffle_ps(a, a, 0xff));
                        out[size_t(y) * b.w + x] = _mm_mul_ps(_mm_mul_ps(a, l), scale);
                    }
                }
                for (int m = 0, w = b.w, h = rows; m < levels; ++m, w /= 2, h /= 2) {
                    const size_t bx = (b.x >> m) / 4, by = ((b.y + from) >> m) / 4, stride = (pg.w >> m) / 4;
                    for (int y = 0; y < h; y += 4)
                        for (int x = 0; x < w; x += 4) {
                            uint32_t px[16];
                            for (int k = 0; k < 16; ++k) px[k] = Srgb(out[size_t(y + k / 4) * w + x + k % 4]);
                            EncodeBlock(px, &pg.mips[m][((by + y / 4) * stride + bx + x / 4) * 8]);
                        }
                    if (m + 1 < levels)
                        for (int y = 0; y < h / 2; ++y)
                            for (int x = 0; x < w / 2; ++x) {
                                const __m128* c = &out[size_t(2 * y) * w + 2 * x];
                                out[size_t(y) * (w / 2) + x] = _mm_mul_ps(
                                    _mm_add_ps(_mm_add_ps(c[0], c[1]), _mm_add_ps(c[w], c[w + 1])), _mm_set1_ps(0.25f));
                            }
                }
            }
        });
        // batches can end up on several pages, so split those
        for (size_t i = 0; i < baked_.size(); ++i) {
            const Baked& b = baked_[i];
            Batch& bt = S.parts[b.batchPart].batches[b.batch];
            const Texture& pg = S.pages[b.page];
            for (int k = b.corner0; k < b.corner0 + count_[i]; ++k) {
                D2& u = bt.uv2[k];
                u = {(b.x + pad + u.u * b.k + 0.5) / pg.w + b.page * 10, (b.y + pad + u.v * b.k + 0.5) / pg.h};
            }
        }
        for (auto& p : S.parts) {
            std::vector<Batch> out;
            for (auto& bt : p.batches) {
                if (S.materials[bt.material].page < 0) {
                    out.push_back(std::move(bt));
                    continue;
                }
                std::vector<Batch> by(pages);
                std::vector<int> to(bt.pos.size(), -1);
                for (size_t i = 0; i < bt.pos.size(); ++i) {
                    const int pg = std::clamp(int((bt.uv2[i].u + 1) / 10), 0, pages - 1);
                    Batch& n = by[pg];
                    to[i] = int(n.pos.size());
                    n.pos.push_back(bt.pos[i]);
                    n.normal.push_back(bt.normal[i]);
                    n.uv.push_back(bt.uv[i]);
                    n.uv2.push_back({bt.uv2[i].u - pg * 10, bt.uv2[i].v});
                }
                for (size_t i = 0; i < bt.tris.size(); ++i)
                    by[std::clamp(int((bt.uv2[bt.tris[i - i % 3]].u + 1) / 10), 0, pages - 1)].tris.push_back(
                        to[bt.tris[i]]);
                for (int g = 0; g < pages; ++g)
                    if (!by[g].tris.empty()) {
                        Material m = S.materials[bt.material];
                        m.page = g;
                        by[g].material = MaterialId(m);
                        out.push_back(std::move(by[g]));
                    }
            }
            p.batches = std::move(out);
        }
    }

    void Finish() {
        for (auto& p : S.parts)
            if (p.entity < 0 && !p.sky && p.lo.x < 1e8f) {
                S.lo = {std::min(S.lo.x, p.lo.x), std::min(S.lo.y, p.lo.y), std::min(S.lo.z, p.lo.z)};
                S.hi = {std::max(S.hi.x, p.hi.x), std::max(S.hi.y, p.hi.y), std::max(S.hi.z, p.hi.z)};
            }
    }

    std::string mapName_;
    Files& fs;
    std::function<void(const char*)> say;
    Scene S;
    Bytes bsp_;
    View b_;
    std::vector<BPlane> planes_;
    std::vector<F3> verts_;
    std::vector<Node> nodes_;
    std::vector<TexInfo> tex_;
    std::vector<std::array<uint32_t, 2>> edges_;
    std::vector<int32_t> surf_;
    std::vector<BModel> models_;
    std::vector<uint32_t> leafFaces_, leafBrushes_;
    std::vector<Brush> brushes_;
    std::vector<Side> sides_;
    std::vector<Disp> disps_;
    std::vector<DispVert> dispVerts_;
    std::vector<Leaf> leafs_;
    std::vector<Face> faces_;
    Bytes light_;
    std::vector<std::pair<int, int>> texSize_;
    std::vector<Vmt> vmts_;
    std::unordered_map<std::string, int> texIds_, matIds_;
    std::map<std::array<int, 3>, int> cells_;
    std::vector<std::vector<int>> faceIn_;  // clusters
    int clusters_ = 0;
    std::unordered_map<std::string, std::optional<Model>> modelCache_;
    std::unordered_map<std::string, Vmt> vmtCache_;
    std::unordered_map<std::string, std::optional<Shine>> shines_;
    std::unordered_map<std::string, int> litIds_;
    std::vector<Baked> baked_;
    std::vector<float> luxels_;
    std::vector<int> count_;
    int skyArea_ = -1, skyPart_ = -1;
    F3 skyCam_;
    float skyScale_ = 16;
    bool propReady_ = false;
    KV propData_;
    std::set<uint32_t> skyFaces_;
    mutable uint64_t read_ = 0;
    bool hdr_ = false;  // what nmrih shows. the other set can be way off
    bool ambReady_ = false, lampsReady_ = false;
    std::vector<Lamp> lamps_;
    Bytes amb_;
    std::vector<std::array<uint32_t, 2>> ambIx_;
};
}
