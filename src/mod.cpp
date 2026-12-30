#include <windows.h>
#include <dxgi1_4.h>
#include <atomic>
#include <mutex>
#include <thread>
#include "sources.h"
#include "nav.h"
#include "sound.h"
#include "sdk/menu.h"
#include "sdk/overlay.h"
#include "sdk/game.h"

#pragma comment(lib, "dxgi.lib")

extern char* Unchained_Image;  // the game, or the stand-in of the tests

namespace feature_maps {

using src::F3;
static const UnchainedApi* g_api;
static void* g_self;

static void Log(const char* fmt, ...) {
    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    g_api->log(g_self, b);
}

static std::wstring Wide(const std::string& s) {
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}

static int g_answer;  // who gave the command, if they joined from another pc

static void Say(const std::wstring& t) {
    if (g_answer)
        g_api->tell(g_self, g_answer, t.c_str());
    else
        g_api->print(g_self, t.c_str());
}

static char* Base() {
    static char* b = reinterpret_cast<char*>(GetModuleHandleW(nullptr));
    return Unchained_Image ? Unchained_Image : b;
}

template <class F>
static F Fn(uint32_t rva) {
    return reinterpret_cast<F>(Base() + rva);
}

template <class F>
static F Virt(void* o, int slot) {
    return reinterpret_cast<F>((*static_cast<void***>(o))[slot / 8]);
}

struct alignas(16) Transform {
    double rot[4];
    Vec3 pos;
    double pad;
    Vec3 scale;
    double pad2;
};

static_assert(sizeof(Transform) == 96);

template <class T>
struct Array {
    T* data;
    int num, max;
};

template <class T>
static Array<T> ViewOf(std::vector<T>& v) {
    return {v.data(), int(v.size()), int(v.size())};
}

static uint64_t Name(const char* s) {
    uint64_t n = 0;
    Fn<void* (*)(uint64_t*, const char*, int)>(off::FNameCtor)(&n, s, 1);
    return n;
}

static Transform At0(Vec3 p) { return {{0, 0, 0, 1}, p, 0, {1, 1, 1}, 0}; }

static bool g_on, g_hud = true;
static double g_scale = 2.2, g_bright = 1, g_worldLight = 0.2, g_playerLight = 1;
static std::wstring g_dir;
static menu::Menu g_menu;
static src::Library g_lib;

static std::atomic<int> g_load{0};            // the worker sets this last. 0 idle, 1 working, 2 finished, 3 failed
static std::unique_ptr<src::Scene> g_loaded;  // the worker owns this while g_load is 1
static std::optional<src::Nmo> g_loadedNmo;
static std::optional<src::Nav> g_loadedNav;
static std::map<std::string, std::string> g_loadedWords;
static std::string g_loadError, g_loadNote, g_loadedZones;
static std::wstring g_loadName;

struct Shape {
    void *draw = nullptr, *solid = nullptr, *clip = nullptr;
    bool shown = true, blocks = true, moving = false;
    bool sky = false, away = false;  // away: can't be seen from here
    double seenAt = 0;
    std::vector<uint64_t> in;
    Vec3 inAt{1e30, 0, 0}, inRot{};
    int part = -1, ent = -1;
    Vec3 pos{}, rot{}, to{}, toRot{};  // to: where the host says it is
};

struct Kept {
    std::vector<src::Batch> batches;
    src::Solid solid, clip;
};

struct Shard {
    void* mesh;
    Vec3 pos, vel, rot, spin;
    double until;
    bool rest = false;
};

struct World {
    std::unique_ptr<src::Scene> scene;
    std::unique_ptr<src::Game> game;
    std::wstring name;
    std::string zones;
    void* actor = nullptr;
    Vec3 origin{}, back{};
    std::optional<src::Nav> nav;
    bool shared = false, again = false, hunt = false;  // shared: one map for everybody, run by the host. hunt: waves
    std::vector<int> ids{1};
    std::vector<Shape> shapes;
    std::vector<int> shapeOf;  // by entity
    std::set<int> moved;
    std::set<int> copied;                // templates make more of these
    std::map<int, std::string> playing;  // sounds that go on, for who comes later
    std::vector<void*> textures, pages;
    std::map<int, void*> mids;
    std::map<int, Kept> keep;  // shapes of things that can break or come again
    std::vector<Shard> shards;

    void* lamp = nullptr;
    F3 glow{-1, 0, 0};
    double glowAt = 0;  // lights the player and their weapon like the map around them
    size_t next = 0;
    int cluster = -1;
    double clusterAt = 0, sightAt = 0;
    bool ready = false;
    double startedAt = 0;
};

static std::unique_ptr<World> g_world;

// somebody who joined. their pc builds the same map, this one keeps a separate state of it for each player
struct Guest {
    bool ready = false, told = false;
    unsigned keys = 0;
    bool useWas = false, swing = false;
    std::string hud;
    void* body = nullptr;
    std::unique_ptr<src::Game> game;
};

static std::map<int, Guest> g_guests;
static std::vector<std::pair<int, std::string>> g_picks;

static struct {
    std::string asked;
    Vec3 origin{};
    double scale = 0;
    bool shared = false;
} g_follow;  // on somebody else's server: the map it told us to build, and where

static std::map<void*, double> g_offLadder;
static void* g_char;   // the player here, or on a server without one whatever stands in the level
static bool g_nobody;  // the second of these
static bool g_useWas;
static int g_shots;
static double g_swingAt, g_volume = 0.6;
static int g_zombies = 120;
static snd::Mixer g_mixer;

static std::mutex g_textLock;  // for the overlay thread
static std::wstring g_title, g_line, g_prompt;
static bool g_textDirty;

static void ShowText(const std::wstring& title, const std::wstring& line, const std::wstring& prompt) {
    std::lock_guard l(g_textLock);
    if (title == g_title && line == g_line && prompt == g_prompt) return;
    g_title = title;
    g_line = line;
    g_prompt = prompt;
    g_textDirty = true;
}

static double Now() {
    static LARGE_INTEGER f = [] {
        LARGE_INTEGER x;
        QueryPerformanceFrequency(&x);
        return x;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return double(t.QuadPart) / f.QuadPart;
}

static void* ObjectClassOf(uint32_t any) {
    void* c = Fn<void* (*)()>(any)();
    return static_cast<char*>(At<void**>(c, off::ClassChain)[0]) - off::ClassChain;
}  // UObject

static void Script(const wchar_t* library, const char* function, void* params) {
    void* o = Fn<void* (*)(void*, void*, const wchar_t*, const wchar_t*, uint32_t, void*, bool, void*)>(
        off::StaticLoadObject)(ObjectClassOf(off::MaterialClass), nullptr, library, nullptr, 0, nullptr, true, nullptr);
    if (!o) {
        static int said;
        if (said++ < 2) Log("%ls not found", library);
        return;
    }
    if (void* f = Fn<void* (*)(void*, uint64_t)>(off::FindFunction)(o, Name(function)))
        Virt<void (*)(void*, void*, void*)>(o, off::VtProcessEvent)(o, f, params);
}

// zombies walk by animation, and the game only animates a few that nobody looks at
static void Awake(bool on) {
    static const wchar_t* lib = L"/Script/Engine.Default__KismetSystemLibrary";
    static std::map<std::wstring, float> old;
    const auto text = [](std::wstring& s) { return Array<wchar_t>{s.data(), int(s.size() + 1), int(s.size() + 1)}; };
    const auto set = [&](const std::wstring& name, float v) {
        std::wstring line = name + L" " + std::to_wstring(v);
        struct {
            void* context;
            Array<wchar_t> line;
            void* player;
        } p{g_char, text(line), nullptr};

        Script(lib, "ExecuteConsoleCommand", &p);
    };
    if (!on) {
        for (auto& [n, v] : std::exchange(old, {})) set(n, v);
        return;
    }
    for (auto [n, v] : {std::pair{L"a.Budget.BudgetMs", 8.f}, {L"a.Budget.MaxTickedOffsreen", 64.f}}) {
        std::wstring name = n;

        struct {
            Array<wchar_t> name;
            float value;
        } p{text(name), 0};

        Script(lib, "GetConsoleVariableFloatValue", &p);
        if (p.value <= 0) continue;
        old.try_emplace(name, p.value);
        set(name, v);
    }
}

static int g_covered = -1;

static void CoverLevel(bool on) {  // the level's own objectives and fog make no sense in this map
    int found = 0;
    for (uint32_t cls : {off::ObjectiveIndicatorClass, off::ObjectiveLogClass}) {
        struct {
            void* context;
            Array<void*> out;
            void* cls;
            bool top;
        } p{g_char, {}, Fn<void* (*)()>(cls)(), false};

        Script(L"/Script/UMG.Default__WidgetBlueprintLibrary", "GetAllWidgetsOfClass", &p);
        for (int i = 0; i < p.out.num; ++i)
            Fn<void (*)(void*, float)>(off::SetRenderOpacity)(p.out.data[i], on ? 0.f : 1.f);
        found += p.out.num;
        if (p.out.data) Fn<void (*)(void*)>(off::Free)(p.out.data);
    }
    {
        struct {
            void* context;
            void* cls;
            Array<void*> out;
        } p{g_char, Fn<void* (*)()>(off::HeightFogClass)(), {}};

        Script(L"/Script/Engine.Default__GameplayStatics", "GetAllActorsOfClass", &p);
        for (int i = 0; i < p.out.num; ++i)
            if (void* c = At<void*>(p.out.data[i], off::RootComponent))
                Fn<void (*)(void*, bool, bool)>(off::SetVisibility)(c, !on, true);
        found += p.out.num * 100;
        if (p.out.data) Fn<void (*)(void*)>(off::Free)(p.out.data);
    }
    if (on && found != g_covered) {
        g_covered = found;
        Log("covered %d objective widgets and %d fogs", found % 100, found / 100);
    }
}

static void* MakeTexture(src::Texture& t) {
    if (t.mips.empty()) return nullptr;

    struct {
        const void* data;
        int64_t num;
    } none{nullptr, 0};

    void* tex = Fn<void* (*)(int, int, uint8_t, uint64_t, const void*)>(off::CreateTexture)(t.w, t.h, uint8_t(t.format),
                                                                                            0, &none);
    if (!tex) return nullptr;
    At<uint8_t>(tex, off::TextureFlags) |= 1;  // there is no file to stream it from
    char* platform = At<char*>(tex, off::TexturePlatformData);
    if (!platform) return nullptr;
    auto& mips = At<Array<char*>>(platform, off::PlatformMips);
    if (mips.num != 1) return nullptr;
    const auto lock = Fn<void* (*)(void*, uint32_t)>(off::BulkLock);
    const auto unlock = Fn<void (*)(void*)>(off::BulkUnlock);
    const auto alloc = Fn<void* (*)(size_t)>(off::Malloc);
    if (void* p = lock(mips.data[0] + off::MipBulk, 2)) memcpy(p, t.mips[0].data(), t.mips[0].size());
    unlock(mips.data[0] + off::MipBulk);
    if (const int n = int(t.mips.size()); n > 1) {
        if (mips.max < n) {
            char** bigger = static_cast<char**>(alloc(sizeof(char*) * n));
            bigger[0] = mips.data[0];
            Fn<void (*)(void*)>(off::Free)(mips.data);
            mips.data = bigger;
            mips.max = n;
        }
        for (int i = 1; i < n; ++i) {
            char* m = static_cast<char*>(alloc(off::MipBytes));
            memset(m, 0, off::MipBytes);
            Fn<void* (*)(void*, int, int, int)>(off::MipCtor)(m, std::max(1, t.w >> i), std::max(1, t.h >> i), 1);
            lock(m + off::MipBulk, 2);
            if (void* p = Fn<void* (*)(void*, int64_t, int64_t)>(off::BulkRealloc)(m + off::MipBulk,
                                                                                   int64_t(t.mips[i].size()), 1))
                memcpy(p, t.mips[i].data(), t.mips[i].size());
            unlock(m + off::MipBulk);
            mips.data[i] = m;
            mips.num = i + 1;
        }
    }
    Virt<void (*)(void*)>(tex, off::VtUpdateResource)(tex);
    std::vector<src::Bytes>().swap(t.mips);
    return tex;
}

struct Info {
    uint64_t name;
    uint8_t assoc;
    int index;
};

struct alignas(16) Rgba {
    float r, g, b, a;
};

static Info Param(const char* n) {
    static std::map<std::string, uint64_t> names;
    auto [it, fresh] = names.try_emplace(n, 0);
    if (fresh) it->second = Name(n);
    return {it->second, 2, -1};
}

static void SetColor(void* mid, const char* n, Rgba c) {
    const Info i = Param(n);
    Fn<void (*)(void*, const Info*, const Rgba*)>(off::SetMidVector)(mid, &i, &c);
}

static void SetNumber(void* mid, const char* n, float v) {
    Fn<void (*)(void*, uint64_t, float)>(off::SetMidScalar)(mid, Param(n).name, v);
}

static void SetTexture(void* mid, const char* n, void* t) {
    const Info i = Param(n);
    if (t) Fn<void (*)(void*, const Info*, void*)>(off::SetMidTexture)(mid, &i, t);
}

constexpr float kGlow = 1.8f;  // 1 on the slider looks like nmrih with hdr on

static void Light(void* mid, const src::Material& m) {
    const float w = float(g_worldLight),
                b = float(g_bright) * kGlow * (m.page >= 0 ? g_world->scene->pageRange[m.page] : 1);
    SetColor(mid, "BaseColorFactor", {m.tint[0] * w, m.tint[1] * w, m.tint[2] * w, m.alpha});
    SetColor(mid, "EmissiveFactor", {m.glow[0], m.glow[1], m.glow[2], 1});
    SetNumber(mid, "EmissiveStrength", b);
}

static void* LoadMaterial(const std::wstring& path) {
    void* cls = Fn<void* (*)()>(off::MaterialClass)();
    const int depth = At<int>(cls, off::ClassDepth);
    if (depth > 0)
        cls = static_cast<char*>(At<void**>(cls, off::ClassChain)[depth - 1]) -
              off::ClassChain;  // UMaterialInterface, the parent of UMaterial
    void* r = Fn<void* (*)(void*, void*, const wchar_t*, const wchar_t*, uint32_t, void*, bool, void*)>(
        off::StaticLoadObject)(cls, nullptr, path.c_str(), nullptr, 0, nullptr, true, nullptr);
    static bool said;
    if (!r && !said) Log("material missing: %ls", path.c_str());
    said |= !r;
    return r;
}

static void* BaseMaterial(const src::Material& m) {
    static const wchar_t* kind[] = {L"Opaque", L"Mask", L"Blend"};
    const std::wstring n = std::wstring(L"MI_Default_") + kind[int(m.look)] + (m.twoSided ? L"_DS" : L"");
    return LoadMaterial(L"/InterchangeAssets/gltf/MaterialInstances/" + n + L"." + n);
}

static void ApplyMaterial(void* comp, int section, int id) {
    World& w = *g_world;
    if (const auto it = w.mids.find(id); it != w.mids.end()) {
        if (it->second) Virt<void (*)(void*, int, void*)>(comp, off::VtSetMaterial)(comp, section, it->second);
        return;
    }
    const src::Material& m = w.scene->materials[id];
    if (m.water && std::max({m.tint[0], m.tint[1], m.tint[2]}) < 0.5f) {  // acid and such keep their colour
        void* water = LoadMaterial(L"/Game/Environments/Materials/Water/MI_WaterSmallBody_Dirty.MI_WaterSmallBody_Dirty");
        if (water) {
            w.mids[id] = water;
            Virt<void (*)(void*, int, void*)>(comp, off::VtSetMaterial)(comp, section, water);
            return;
        }
    }
    void* base = BaseMaterial(m);
    void* mid =
        base ? Virt<void* (*)(void*, int, void*, uint64_t)>(comp, off::VtCreateMid)(comp, section, base, 0) : nullptr;
    w.mids[id] = mid;
    if (!mid) return;
    // textures live as long as a material uses them, so make them right before it
    auto texture = [&](std::vector<void*>& made, std::vector<src::Texture>& from, int i) -> void* {
        if (i < 0) return nullptr;
        if (!made[i]) made[i] = MakeTexture(from[i]);
        return made[i];
    };
    void* own = texture(w.textures, w.scene->textures, m.texture);
    SetTexture(mid, "BaseColorTexture", own);
    void* page = texture(w.pages, w.scene->pages, m.page);
    void* shine = texture(w.textures, w.scene->textures, m.shine);
    SetTexture(mid, "EmissiveTexture", page ? page : shine ? shine : own);
    SetNumber(mid, "EmissiveTexture_TexCoord", page ? 1.f : 0.f);
    SetNumber(mid, "MetallicFactor", 0);
    SetNumber(mid, "RoughnessFactor", 0.95f);
    SetNumber(mid, "AlphaCutoff", 0.5f);
    Light(mid, m);
}

using Vecs = Array<Vec3>;

// still: what stands on it needs no name both pcs know, so the server can correct where players are
static void* AddMesh(bool still = false) {
    void* m = Fn<void* (*)(void*, void*, uint64_t, int, void*, bool, void*, void*)>(off::NewObject)(
        g_world->actor, Fn<void* (*)()>(off::ProcMeshClass)(), 0, 0, nullptr, false, nullptr, nullptr);
    if (!m) return nullptr;
    if (still) At<uint8_t>(m, off::Mobility) = 1;
    const Transform t = At0({});
    Fn<void (*)(void*, void*)>(off::PostCreateComponent)(g_world->actor, m);
    Fn<void (*)(void*, void*, bool, const Transform*)>(off::FinishAddComponent)(g_world->actor, m, false, &t);
    return m;
}

static void Section(void* mesh, int i, std::vector<Vec3>& pos, std::vector<Vec3>& nrm, std::vector<src::D2>& uv,
                    std::vector<src::D2>& uv2, std::vector<int>& tris, bool collide) {
    const Array<int> none{};
    Vecs p = ViewOf(pos), n = ViewOf(nrm);
    Array<int> t = ViewOf(tris);
    auto a = ViewOf(uv), b = ViewOf(uv2);
    Fn<void (*)(void*, int, const void*, const void*, const void*, const void*, const void*, const void*, const void*,
                const void*, const void*, bool)>(off::CreateSection)(mesh, i, &p, &t, &n, &a, &b, &none, &none, &none,
                                                                     &none, collide);
}

static void Show(Shape& s, Vec3 pos, Vec3 rot, bool shown, bool blocks) {
    s.pos = pos;
    s.rot = rot;
    for (void* c : {s.draw, s.solid, s.clip})
        if (c && !s.sky && (shown || blocks || s.shown))
            Fn<void (*)(void*, const Vec3*, const Vec3*, bool, void*, uint8_t)>(off::SetWorldPose)(c, &pos, &rot, false,
                                                                                                   nullptr, 1);
    if (s.draw && !s.away && shown != s.shown) Fn<void (*)(void*, bool, bool)>(off::SetVisibility)(s.draw, shown, false);
    s.shown = shown;
    for (void* c : {s.solid, s.clip})
        if (c && blocks != s.blocks) Virt<void (*)(void*, uint8_t)>(c, off::VtSetCollisionEnabled)(c, blocks ? 3 : 0);
    s.blocks = blocks;
}

static void Place(Shape& s) {
    World& w = *g_world;
    const src::Pose at = w.game->Where(s.ent);
    const src::Angles3 a = src::ToAngles(at);
    const Vec3 q = w.scene->P(s.sky ? (at.t - w.scene->skyCam) * w.scene->skyScale : at.t);
    Show(s, {w.origin.x + q.x, w.origin.y + q.y, w.origin.z + q.z}, {-a.pitch, -a.yaw, a.roll}, w.game->Visible(s.ent),
         w.game->SolidNow(s.ent));
}

template <class P>
static void Call(void* o, const char* name, P params) {
    if (void* f = Fn<void* (*)(void*, uint64_t)>(off::FindFunction)(o, Name(name)))
        Virt<void (*)(void*, void*, void*)>(o, off::VtProcessEvent)(o, f, &params);
}

static void* Wall(src::Solid& from, bool still) {
    if (from.tris.empty()) return nullptr;
    void* m = AddMesh(still);
    if (!m) return nullptr;
    std::vector<Vec3> n(from.pos.size(), Vec3{0, 0, 1});
    std::vector<src::D2> uv(from.pos.size()), no;
    Fn<void (*)(void*, bool, bool)>(off::SetVisibility)(m, false, false);
    Virt<void (*)(void*, uint64_t, bool)>(m, off::VtSetCollisionProfile)(m, Name("BlockAll"), true);
    Section(m, 0, from.pos, n, uv, no, from.tris, true);
    return m;
}

static void Fill(Shape& s, std::vector<src::Batch>& batches, src::Solid& solid, src::Solid& clip) {
    s.away = false;
    if (!batches.empty() && (s.draw = AddMesh()))
        for (int k = 0; auto& b : batches) {
            Section(s.draw, k, b.pos, b.normal, b.uv, b.uv2, b.tris, false);
            ApplyMaterial(s.draw, k++, b.material);
        }
    s.solid = Wall(solid, s.ent < 0);

    struct {
        uint8_t channel, response;
    } players{24, 0};

    const src::Scene& scene = *g_world->scene;
    if (const int e = scene.parts[s.part].entity; s.solid && e >= 0 && src::Game::Debris(scene.entities[e]))
        Call(s.solid, "SetCollisionResponseToChannel", players);
    if ((s.clip = Wall(clip, s.ent < 0))) {  // zombies and bullets go through
        players.response = 2;
        Call(s.clip, "SetCollisionResponseToAllChannels", uint8_t(0));
        Call(s.clip, "SetCollisionResponseToChannel", players);
    }
}

static void BuildPart(size_t i) {
    World& w = *g_world;
    src::Part& p = w.scene->parts[i];
    Shape& s = w.shapes[i];
    s.part = int(i);
    s.ent = p.entity;
    if (p.entity >= 0) w.shapeOf[p.entity] = int(i);
    Fill(s, p.batches, p.solid, p.clip);
    if (p.sky && s.draw) {
        Fn<void (*)(void*, bool)>(off::SetCastShadow)(s.draw, false);
        if (int(i) != w.scene->skyBox) {
            s.sky = true;
            const double k = src::kFar * (s.ent < 0 ? 1 : w.scene->skyScale);
            Call(s.draw, "SetWorldScale3D", Vec3{k, k, k});
        }
    }
    if (p.entity >= 0) {
        const src::Entity& e = w.scene->entities[p.entity];
        const bool breaks = e.cls.starts_with("func_breakable") ||
                            (e.health > 0 && (e.cls.starts_with("func_physbox") || e.cls.starts_with("prop_")));
        if (breaks || w.copied.count(p.entity))
            w.keep[int(i)] = {std::move(p.batches), std::move(p.solid), std::move(p.clip)};
    }
    std::vector<src::Batch>().swap(p.batches);
    p.solid = p.clip = {};
    if (s.ent >= 0) Place(s);
}

static void* WorldObject() {
    return Fn<void* (*)(void*, void*, int)>(off::WorldFromContext)(At<void*>(Base(), off::GEngine), g_char, 1);
}

static Vec3 CharAt() { return At<Transform>(At<void*>(g_char, off::RootComponent), off::ComponentToWorld).pos; }

static double Rand(double a, double b) { return a + (b - a) * std::rand() / RAND_MAX; }

static bool Trace(const Vec3& a, const Vec3& b, float& time) {
    alignas(16) char hit[0x200]{};
    Array<void*> ignore{&g_char, 1, 1};
    const float red[4]{1, 0, 0, 1};
    const bool r = Fn<bool (*)(void*, const Vec3*, const Vec3*, uint8_t, bool, const Array<void*>*, int, void*, bool,
                               const float*, const float*, float)>(off::LineTrace)(g_char, &a, &b, 0, false, &ignore, 0,
                                                                                   hit, true, red, red, 0.f);
    time = r ? std::clamp(At<float>(hit, 4), 0.f, 1.f) : 1;
    return r;
}

// the thing itself comes apart: a few pieces share its cut up surface
static void Shatter(int part, const src::Pose& at, F3 from) {
    World& w = *g_world;
    const auto it = w.keep.find(part);
    if (it == w.keep.end() || w.shards.size() > 60) return;

    struct Tri {
        Vec3 p[3], n[3];
        src::D2 a[3], b[3];
        int mat;
        Vec3 mid;
    };

    std::vector<Tri> tris;
    const double most = 26 * w.scene->scale;
    auto len = [](Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); };
    for (auto& b : it->second.batches)
        for (size_t i = 0; i + 2 < b.tris.size(); i += 3) {
            Tri t;
            t.mat = b.material;
            for (int k = 0; k < 3; ++k) {
                const int v = b.tris[i + k];
                t.p[k] = b.pos[v];
                t.n[k] = b.normal[v];
                t.a[k] = b.uv[v];
                t.b[k] = b.uv2[v];
            }
            tris.push_back(t);
        }
    for (size_t i = 0; i < tris.size() && tris.size() < 1500;) {
        int e = 0;
        double best = 0;
        for (int k = 0; k < 3; ++k)
            if (const double l = len(tris[i].p[k], tris[i].p[(k + 1) % 3]); l > best) best = l, e = k;
        if (best <= most) {
            ++i;
            continue;
        }
        Tri x = tris[i], y = x;
        const int f = (e + 1) % 3;
        auto mid = [](Vec3 a, Vec3 b) { return Vec3{(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2}; };
        auto mid2 = [](src::D2 a, src::D2 b) { return src::D2{(a.u + b.u) / 2, (a.v + b.v) / 2}; };
        x.p[f] = y.p[e] = mid(x.p[e], x.p[f]);
        x.a[f] = y.a[e] = mid2(x.a[e], x.a[f]);
        x.b[f] = y.b[e] = mid2(x.b[e], x.b[f]);
        tris[i] = x;
        tris.push_back(y);
    }
    if (tris.empty()) return;
    for (auto& t : tris)
        t.mid = {(t.p[0].x + t.p[1].x + t.p[2].x) / 3, (t.p[0].y + t.p[1].y + t.p[2].y) / 3,
                 (t.p[0].z + t.p[1].z + t.p[2].z) / 3};
    const int pieces = std::clamp(int(tris.size() / 4), 3, 12);
    std::vector<Vec3> seed;
    for (int i = 0; i < pieces; ++i) seed.push_back(tris[std::rand() % tris.size()].mid);
    std::vector<std::vector<Tri*>> group(pieces);
    for (auto& t : tris) {
        int g = 0;
        for (int i = 1; i < pieces; ++i)
            if (len(seed[i], t.mid) < len(seed[g], t.mid)) g = i;
        group[g].push_back(&t);
    }
    const src::Angles3 a = src::ToAngles(at);
    const double k = w.scene->scale;
    for (auto& g : group)
        if (!g.empty()) {
            Vec3 c{};
            for (auto* t : g) c = {c.x + t->mid.x / g.size(), c.y + t->mid.y / g.size(), c.z + t->mid.z / g.size()};
            void* m = AddMesh();
            if (!m) return;
            std::map<int, src::Batch> by;
            for (auto* t : g) {
                auto& b = by[t->mat];
                for (int i = 0; i < 3; ++i) {
                    b.tris.push_back(int(b.pos.size()));
                    b.pos.push_back({t->p[i].x - c.x, t->p[i].y - c.y, t->p[i].z - c.z});
                    b.normal.push_back(t->n[i]);
                    b.uv.push_back(t->a[i]);
                    b.uv2.push_back(t->b[i]);
                }
            }
            int s = 0;
            for (auto& [mat, b] : by) {
                Section(m, s, b.pos, b.normal, b.uv, b.uv2, b.tris, false);
                ApplyMaterial(m, s++, mat);
            }
            Fn<void (*)(void*, bool)>(off::SetCastShadow)(m, false);
            const F3 local{float(c.x / k), float(-c.y / k), float(c.z / k)}, world = at * local,
                                                                             push = src::Norm(world - from);
            const Vec3 q = w.scene->P(world);
            w.shards.push_back({m,
                                {w.origin.x + q.x, w.origin.y + q.y, w.origin.z + q.z},
                                {push.x * 180 + Rand(-120, 120), -push.y * 180 + Rand(-120, 120), Rand(20, 260)},
                                {-a.pitch, -a.yaw, a.roll},
                                {Rand(-300, 300), Rand(-300, 300), Rand(-300, 300)},
                                Now() + Rand(5, 8)});
        }
}

static void MoveShards(double dt) {
    auto& v = g_world->shards;
    dt = std::min(dt, 0.05);
    for (auto& s : v)
        if (!s.rest) {
            s.vel.z -= 1500 * dt;
            const Vec3 to{s.pos.x + s.vel.x * dt, s.pos.y + s.vel.y * dt, s.pos.z + s.vel.z * dt};
            float t = 1;
            if (Trace(s.pos, {to.x, to.y, s.pos.z}, t))
                s.vel.x = s.vel.y = 0;
            else
                s.pos.x = to.x, s.pos.y = to.y;
            if (Trace(s.pos, {s.pos.x, s.pos.y, to.z}, t)) {
                s.pos.z += (to.z - s.pos.z) * t - std::copysign(1.0, s.vel.z);
                s.rest = s.vel.z < 0 && s.vel.z > -160;
                s.vel = {s.vel.x * 0.4, s.vel.y * 0.4, -s.vel.z * 0.3};
                s.spin = {s.spin.x * 0.4, s.spin.y * 0.4, s.spin.z * 0.4};
            } else
                s.pos.z = to.z;
            s.rot = {s.rot.x + s.spin.x * dt, s.rot.y + s.spin.y * dt, s.rot.z + s.spin.z * dt};
            Fn<void (*)(void*, const Vec3*, const Vec3*, bool, void*, uint8_t)>(off::SetWorldPose)(
                s.mesh, &s.pos, &s.rot, false, nullptr, 1);
        }
    std::erase_if(v, [](const Shard& s) {
        if (Now() < s.until) return false;
        Virt<void (*)(void*, bool)>(s.mesh, off::VtDestroyComponent)(s.mesh, false);
        return true;
    });
}

// the map glows with its own stored light. the level below may be pitch dark, so this lights hands and weapons
static bool IsPrimitive(void* o) {
    void* cls = At<void*>(o, off::ObjectClass);
    void* want = Fn<void* (*)()>(off::PrimitiveClass)();
    const int d = At<int>(want, off::ClassDepth);
    return cls && d <= At<int>(cls, off::ClassDepth) &&
           At<void**>(cls, off::ClassChain)[d] == static_cast<char*>(want) + off::ClassChain;
}

static void Touch(void* component, int depth,
                  int& budget) {  // everything attached to the player also takes light from the second channel
    if (!component || depth > 8 || --budget < 0) return;
    if (IsPrimitive(component))
        Fn<void (*)(void*, bool, bool, bool)>(off::SetLightingChannels)(component, true, true, false);
    const auto kids = At<Array<void*>>(component, off::AttachChildren);
    for (int i = 0; i < kids.num && i < 200; ++i) Touch(kids.data[i], depth + 1, budget);
}

static void LightPlayer(F3 eye, F3 look, const Vec3& at, double dt) {
    World& w = *g_world;
    if (!w.scene->lightAt) return;
    if (!w.lamp) {
        void* l = Fn<void* (*)(void*, void*, uint64_t, int, void*, bool, void*, void*)>(off::NewObject)(
            w.actor, Fn<void* (*)()>(off::PointLightClass)(), 0, 0, nullptr, false, nullptr, nullptr);
        if (!l) return;
        w.lamp = l;
        At<uint8_t>(l, off::LightUnits) = 1;
        At<float>(l, off::LightRadius) = 400;
        At<float>(l, off::LightIntensity) = 0;
        At<uint8_t>(l, off::LightChannels) = uint8_t((At<uint8_t>(l, off::LightChannels) & ~7) | 2);
        const Transform t = At0(at);
        Fn<void (*)(void*, void*)>(off::PostCreateComponent)(w.actor, l);
        Fn<void (*)(void*, void*, bool, const Transform*)>(off::FinishAddComponent)(w.actor, l, false, &t);
        Fn<void (*)(void*, bool)>(off::SetLightShadows)(l, false);
    }
    const double flat = std::max(0.2, std::hypot(double(look.x), double(look.y)));
    const Vec3 to{at.x - look.x / flat * 60, at.y + look.y / flat * 60, at.z + 60 + 50},
        turn{};  // above and behind the eyes
    Fn<void (*)(void*, const Vec3*, const Vec3*, bool, void*, uint8_t)>(off::SetWorldPose)(w.lamp, &to, &turn, false,
                                                                                           nullptr, 1);
    if (Now() < w.glowAt) return;
    w.glowAt = Now() + 0.1;
    static int turnTo;
    if (turnTo++ % 5 == 0) {
        int budget = 300;
        Touch(At<void*>(g_char, off::RootComponent), 0, budget);
    }
    F3 want = w.scene->lightAt(eye);
    want = {std::max(want.x, 0.05f), std::max(want.y, 0.05f), std::max(want.z, 0.05f)};
    const float ease = w.glow.x < 0 ? 1.f : float(std::min(1.0, 0.35 + dt));
    w.glow = w.glow.x < 0 ? want : w.glow + (want - w.glow) * ease;
    const float top = std::max({w.glow.x, w.glow.y, w.glow.z, 1e-4f});
    auto byte = [&](float v) { return uint32_t(std::lround(std::pow(std::clamp(v / top, 0.f, 1.f), 1 / 2.2f) * 255)); };
    Fn<void (*)(void*, uint32_t)>(off::SetLightColor)(
        w.lamp, byte(w.glow.z) | byte(w.glow.y) << 8 | byte(w.glow.x) << 16 | 0xff000000u);
    At<float>(w.lamp, off::LightIntensity) = float(top * 4.7 * kGlow * g_bright * g_playerLight);
    Fn<void (*)(void*)>(off::UpdateBrightness)(w.lamp);  // candelas that match the map at about 1.2 m
}

constexpr double kHalf = 88, kEye = 60;  // centre of the player to feet and eyes, in centimetres

static void Go(Vec3 at, double yaw) {
    if (g_nobody) return;
    const Vec3 rot{0, yaw, 0};
    Virt<bool (*)(void*, const Vec3*, const Vec3*, bool, bool)>(g_char, off::VtTeleportTo)(g_char, &at, &rot, false,
                                                                                           true);
    void *who, *move;
    if (g_api->player(&who, &move) && who == g_char)
        At<Vec3>(move, off::Velocity) = {0, 0, 0};  // no fall damage from before
    if (void* pc = At<void*>(g_char, off::PawnController)) At<Vec3>(pc, off::ControlRotation) = rot;
}

static Vec3 Standing(F3 feet) {
    const Vec3 q = g_world->scene->P(feet), &o = g_world->origin;
    return {o.x + q.x, o.y + q.y, o.z + q.z + kHalf + 4};
}

static void GoTo(F3 feet, float yaw) {
    if (!g_api->joined()) Go(Standing(feet), -yaw);
}  // on a server, it moves us

static std::pair<F3, float> Start() {
    if (const auto s = g_world->game->Spawn()) return *s;
    const src::Scene& c = *g_world->scene;
    return {{(c.lo.x + c.hi.x) / 2, (c.lo.y + c.hi.y) / 2, c.hi.z}, 0.f};
}

static void Spawn() {
    const auto s = Start();
    GoTo(s.first, s.second);
}

static void Send(void* body, Vec3 at,
                 double yaw) {  // their view turns by a message to their pc
    const Vec3 rot{0, yaw, 0};
    Virt<bool (*)(void*, const Vec3*, const Vec3*, bool, bool)>(body, off::VtTeleportTo)(body, &at, &rot, false, true);
    if (void* m = At<void*>(body, off::CharacterMovement)) At<Vec3>(m, off::Velocity) = {0, 0, 0};
    void* pc = At<void*>(body, off::PawnController);
    void* f = pc ? Fn<void* (*)(void*, uint64_t)>(off::FindFunction)(pc, Name("ClientSetRotation")) : nullptr;

    struct {
        Vec3 r;
        bool reset;
    } p{rot, false};

    if (f) Virt<void (*)(void*, void*, void*)>(pc, off::VtProcessEvent)(pc, f, &p);
}

static std::string Plain(const std::wstring& n) {
    std::string s;
    for (wchar_t c : n) s += c >= 32 && c < 127 ? char(c) : '_';
    return s;
}

static void Share() {  // so that scripts can work in the map's own units
    if (!g_world || !g_world->ready) {
        for (auto* n : {"map.name", "map.origin", "map.scale", "map.zones", "all.map.name", "all.map.origin",
                        "all.map.scale", "all.map.shared"})
            g_api->share(g_self, n, nullptr);
        return;
    }
    char b[120], c[40];
    const bool host = !g_api->joined();
    const Vec3 o = g_world->origin;
    snprintf(b, sizeof b, "%.3f %.3f %.3f", o.x, o.y, o.z);
    g_api->share(g_self, "map.origin", b);
    snprintf(c, sizeof c, "%.4f", g_world->scene->scale);
    g_api->share(g_self, "map.scale", c);
    const std::string s = Plain(g_world->name);
    g_api->share(g_self, "map.zones", g_world->zones.empty() ? nullptr : g_world->zones.c_str());
    g_api->share(g_self, "map.name", s.c_str());
    if (host) {
        g_api->share(g_self, "all.map.origin", b);
        g_api->share(g_self, "all.map.scale", c);
        g_api->share(g_self, "all.map.shared", g_world->shared ? "1" : "0");
        g_api->share(g_self, "all.map.name", s.c_str());
    }
}

static bool Admin(int id) {
    std::pair<int, bool> r{id, false};
    g_api->clients(g_self, &r, [](void* p, const UnchainedClient* c) {
        auto& r = *static_cast<std::pair<int, bool>*>(p);
        if (c->id == r.first) r.second = c->admin;
    });
    return r.second;
}

static std::map<int, void*> Joined() {
    std::map<int, void*> r;
    if (!g_api->joined())
        g_api->clients(g_self, &r, [](void* p, const UnchainedClient* c) {
            if (!c->host) (*static_cast<std::map<int, void*>*>(p))[c->id] = c->character;
        });
    return r;
}

static void Quiet();
static void Obey(const src::Act& a, const std::vector<int>& ids, src::Game& g);
static void Broke(int ent, bool broken, F3 from);

static void Remove(bool goBack) {  // only while the level it stands in is open
    if (!g_world) return;
    ShowText(L"", L"", L"");
    if (!g_api->joined()) g_api->call_native(g_self, "source-maps.do", "clear");
    Quiet();
    if (g_char && g_api->world() == g_char) {
        if (goBack && g_world->ready && !g_api->joined()) {
            Go(g_world->back, 0);
            for (auto& [id, body] : Joined())
                if (auto& g = g_guests[id]; g.ready && body) Send(body, g_world->back, 0);
        }
        g_guests.clear();
        if (g_world->lamp) Virt<void (*)(void*, bool)>(g_world->lamp, off::VtDestroyComponent)(g_world->lamp, false);
        CoverLevel(false);
        Awake(false);
        for (auto& s : g_world->shards) Virt<void (*)(void*, bool)>(s.mesh, off::VtDestroyComponent)(s.mesh, false);
        for (auto& s : g_world->shapes)
            for (void* c : {s.draw, s.solid, s.clip})
                if (c) Virt<void (*)(void*, bool)>(c, off::VtDestroyComponent)(c, false);
    }
    g_world.reset();
    Share();
}

static F3 LookOf(void* body) {
    void* pc = At<void*>(body, off::PawnController);
    if (!pc) return {1, 0, 0};
    const Vec3 r = At<Vec3>(pc, off::ControlRotation);
    const double d = 0.0174532925;
    return {float(std::cos(r.x * d) * std::cos(r.y * d)), float(-std::cos(r.x * d) * std::sin(r.y * d)),
            float(std::sin(r.x * d))};
}

static F3 InMap(const Vec3& c, double z) {
    const World& w = *g_world;
    const double k = 1 / w.scene->scale;
    return {float((c.x - w.origin.x) * k), float(-(c.y - w.origin.y) * k), float((c.z + z - w.origin.z) * k)};
}

#include "stage.h"

static bool Begin() {
    const Vec3 here = CharAt(), back = g_world && g_world->ready ? g_world->back : here;
    Remove(true);  // wait on the level: the old floor is about to go
    g_world = std::make_unique<World>();
    World& w = *g_world;
    w.scene = std::move(g_loaded);
    w.name = g_loadName;
    w.zones = std::move(g_loadedZones);
    w.back = back;
    w.startedAt = Now();
    const src::Scene& s = *w.scene;
    const double k = s.scale;
    w.origin = {back.x - (s.lo.x + s.hi.x) / 2 * k, back.y + (s.lo.y + s.hi.y) / 2 * k, back.z + 40000 - s.lo.z * k};
    if (g_api->joined()) w.origin = g_follow.origin;
    w.shapes.resize(s.parts.size());
    w.shapeOf.assign(s.entities.size(), -1);
    w.nav = std::move(g_loadedNav);
    const bool joined = g_api->joined();
    // a map with zombies or objectives is the same for everybody. others, such as climbing maps, each play for
    // themselves
    w.shared = joined ? g_follow.shared : g_loadedNmo || std::any_of(s.entities.begin(), s.entities.end(), [](auto& e) {
                                              return e.cls.starts_with("npc_nmrih") || e.cls.starts_with("overlord_") ||
                                                     e.cls == "func_zombie_spawn" || e.cls == "nmrih_game_state" ||
                                                     e.cls == "item_inventory_box";
                                          });
    w.textures.resize(s.textures.size());
    w.pages.resize(s.pages.size());
    w.hunt =
        std::any_of(s.entities.begin(), s.entities.end(), [](auto& e) { return e.cls == "overlord_wave_controller"; });
    w.game = std::make_unique<src::Game>(s, std::move(g_loadedNmo), std::random_device{}());
    w.game->words = std::move(g_loadedWords);
    w.game->say = [](const std::string& t) {
        if (g_world->ready) Say(Wide(t));
    };
    w.game->act = [](const src::Act& a) { Obey(a, g_world->ids, *g_world->game); };
    w.game->hit = [](int e, bool broken) {
        World& w = *g_world;
        if (!w.ready) return;
        const F3 from = InMap(CharAt(), 0);
        Broke(e, broken, from);
        if (w.shared && !g_api->joined())
            for (auto& [id, g] : g_guests) {
                char b[120];
                snprintf(b, sizeof b, "b\t%d\t%d\t%.0f\t%.0f\t%.0f", e, int(broken), from.x, from.y, from.z);
                Tell(id, b);
            }
    };
    if (const bool script = !joined && w.shared && g_api->has_native(g_self, "source-maps.do"); script) {
        w.game->npcs = g_zombies > 0;
        w.game->mostNpcs = g_zombies;
        w.game->items = true;
        w.game->give = [](int who, const std::string& cls) {
            const auto& ids = g_world->ids;
            if (size_t(who) >= ids.size() || !ids[who]) return false;
            const char* r = g_api->call_native(g_self, "source-maps.do",
                                               ("give\t" + std::to_string(ids[who]) + "\t" + cls).c_str());
            return r && *r == '1';
        };
        w.game->take = [](int who, const std::string& cls) {
            const auto& ids = g_world->ids;
            if (size_t(who) >= ids.size() || !ids[who]) return false;
            const char* r = g_api->call_native(g_self, "source-maps.do",
                                               ("take\t" + std::to_string(ids[who]) + "\t" + cls).c_str());
            return r && *r == '1';
        };
        w.game->busy = [](int who) {
            const auto& ids = g_world->ids;
            if (size_t(who) >= ids.size() || !ids[who]) return false;
            const char* r = g_api->call_native(g_self, "source-maps.do", ("aimed\t" + std::to_string(ids[who])).c_str());
            return r && *r == '1';
        };
        w.game->box = [](int who, int ent) {
            const auto& ids = g_world->ids;
            if (size_t(who) >= ids.size() || !ids[who]) return false;
            std::string t = "box\t" + std::to_string(ids[who]);
            if (ent >= 0) {
                t += g_world->game->ents[ent].Num("uncategorized") ? "\t1" : "\t0";
                for (auto& g : g_world->game->st[ent].goods) t += "\t" + g;
            }
            const char* r = g_api->call_native(g_self, "source-maps.do", t.c_str());
            return r && *r == '1';
        };
        w.game->floor = [](F3 p, float far1) {
            float t;
            return Trace(ToWorld(p), ToWorld(p - F3{0, 0, far1}), t) ? t * far1 : -1.f;
        };
        w.game->way = [](F3 a, F3 b) {
            float t;
            Trace(ToWorld(a), ToWorld(b), t);
            return t;
        };
        w.game->walk = [](F3 p) { return !g_world->nav || g_world->nav->Spawnable(p); };
        w.game->seen = [](F3 p) {
            for (auto& b : g_world->game->bodies)
                if (b.p.alive && src::Len(b.p.eye - p) < 2000 && src::Dot(src::Norm(p - b.p.eye), b.p.look) > 0.3f &&
                    Clear(b.p.eye, p))
                    return true;
            return false;
        };
    }
    w.game->Start();
    w.copied = w.game->Copied();
    void* world = WorldObject();
    if (!world) {
        g_world.reset();
        return false;
    }
    alignas(16) char params[0x200]{};
    Fn<void* (*)(void*)>(off::SpawnParamsCtor)(params);
    params[0x30] = 1;
    params[0x32] |= 4;
    const Transform t = At0(w.origin);
    w.actor = Fn<void* (*)(void*, void*, const Transform*, void*)>(off::SpawnActor)(
        world, Fn<void* (*)()>(off::MeshActorClass)(), &t, params);
    if (!w.actor) {
        g_world.reset();
        return false;
    }
    if (void* m = At<void*>(w.actor, off::MeshComponent)) Virt<void (*)(void*, int)>(m, off::VtSetMobility)(m, 2);
    Fn<void (*)(void*, const Transform*, bool, void*, uint8_t)>(off::FinishSpawning)(w.actor, &t, false, nullptr, 1);
    return true;
}

static void Again() {
    World& w = *g_world;
    w.again = false;
    if (!g_api->joined()) g_api->call_native(g_self, "source-maps.do", "clear");
    Quiet();
    Do(Fmt("ground\t%.0f\t%.0f\t%.0f", w.back.x, w.back.y, w.back.z));
    w.game->Start();
    for (size_t i = w.scene->entities.size(); i < w.game->ents.size(); ++i) MakeCopy(int(i), w.game->Origin(int(i)));
    Spawn();
    if (w.shared)
        for (auto& [id, g] : g_guests) g.body = nullptr;
}

static void Build() {  // a little every frame, so the game keeps responding
    World& w = *g_world;
    const double until = Now() + 0.012;
    while (w.next < w.shapes.size()) {
        BuildPart(w.next++);
        if (Now() > until) break;
    }
    if (w.next < w.shapes.size()) {
        ShowText(w.name, L"Building the map " + std::to_wstring(100 * w.next / w.shapes.size()) + L"%", L"");
        return;
    }
    w.ready = true;
    if (!g_api->joined()) Awake(true);
    Share();
    g_shots = 0;
    g_swingAt = 0;
    g_covered = -1;
    std::vector<src::Texture>().swap(w.scene->textures);
    if (!w.shared || !g_api->joined()) Again();
    if (g_api->joined()) g_api->say(g_self, (L"/source-maps-ready " + Wide(Plain(w.name))).c_str());
    Log("%ls built in %.1f s: %d parts, %d materials", w.name.c_str(), Now() - w.startedAt, int(w.shapes.size()),
        int(w.mids.size()));
    if (w.scene->missing) Log("%d files were not found", w.scene->missing);
}

static bool Focused() {
    static HWND w;
    if (!IsWindow(w)) w = overlay::GameWindow();
    return w && GetForegroundWindow() == w;
}

static bool Down(int vk) { return Focused() && (GetAsyncKeyState(vk) & 0x8000); }

static void Climb(void* move, const Vec3& input, F3 feet, F3 look, bool jump, double dt) {
    const F3 c = feet + F3{0, 0, 36};
    bool on = false;
    for (auto& l : g_world->scene->ladders) {
        bool in = !l.planes.empty();
        for (auto& p : l.planes)
            if (src::Dot(p.n, c) - p.d > std::abs(p.n.x) * 18 + std::abs(p.n.y) * 18 + std::abs(p.n.z) * 36) {
                in = false;
                break;
            }
        if (in) {
            on = true;
            break;
        }
    }
    auto& mode = At<uint8_t>(move, off::MovementMode);
    auto& off = g_offLadder[move];
    off -= dt;
    if (!on || off > 0 || (mode != 1 && mode != 3)) return;
    if (jump && mode == 3) {
        const double flat = std::max(0.05, double(std::hypot(look.x, look.y))), push = 270 * g_world->scene->scale;
        off = 0.3;
        At<Vec3>(move, off::Velocity) = {look.x / flat * push, -look.y / flat * push, push * 0.3};
        return;
    }
    const double len = std::hypot(input.x, input.y), speed = 200 * g_world->scene->scale;
    const double ahead =
        len > 0.01 ? (input.x * look.x - input.y * look.y) / (len * std::max(0.05, double(std::hypot(look.x, look.y))))
                   : 0;
    if (mode == 1 && ahead <= 0.1) return;  // walking past the bottom
    if (ahead < -0.1 && look.z > -0.4f && mode == 1) return;
    if (mode == 1) mode = 3;
    const double up = ahead * (look.z > -0.5f ? 1 : -1);
    At<Vec3>(move, off::Velocity) = {len > 0.01 ? input.x / len * 80 : 0, len > 0.01 ? input.y / len * 80 : 0,
                                     up * speed};
}

static std::wstring Heading(const src::Player& p) {
    const auto g = g_world->game->Goal();
    if (!g) return L"";
    const F3 d = *g - p.eye;
    const double a = std::atan2(p.look.x * d.y - p.look.y * d.x, p.look.x * d.x + p.look.y * d.y);
    static const wchar_t* arrow[] = {L"\u2191", L"\u2196", L"\u2190", L"\u2199",
                                     L"\u2193", L"\u2198", L"\u2192", L"\u2197"};
    return std::wstring(arrow[(int(std::lround(a / 0.785398)) + 8) % 8]) + L" " +
           std::to_wstring(int(src::Len(d) * g_world->scene->scale / 100)) + L" m";
}

// before every step of every player, the same on their pc and on the server
static void (*oPerform)(void*, float);

static void hkPerform(void* move, float dt) {
    if (void* body = g_on && g_world && g_world->ready ? At<void*>(move, off::CharacterOwner) : nullptr;
        body && At<uint8_t>(body, off::LocalRole) >= 2) {
        Tug(body, move, dt);
        if (!g_world->scene->ladders.empty())
            if (void* root = At<void*>(body, off::RootComponent))
                Climb(move, At<Vec3>(move, off::Acceleration),
                      InMap(At<Transform>(root, off::ComponentToWorld).pos, -kHalf), LookOf(body),
                      (At<uint8_t>(body, off::JumpFlags) & 8) != 0, dt);
    }
    oPerform(move, dt);
}

static void Others(double dt) {
    World& w = *g_world;
    if (g_api->joined() || w.shared) return;
    const auto all = Joined();
    std::erase_if(g_guests, [&](auto& g) { return !all.count(g.first); });
    for (auto& [id, body] : all) {
        Guest& g = g_guests[id];
        if (!g.ready || !body || g_api->shared(("replay." + std::to_string(id)).c_str()))
            continue;  // a recorded run sets nothing off
        const auto spawn = [&] {
            const auto s = Start();
            Send(body, Standing(s.first), -s.second);
        };
        if (!g.game) {
            g.game = std::make_unique<src::Game>(*w.scene, std::nullopt, std::random_device{}());
            g.game->act = [id = id](const src::Act& a) {  // their own pc does the rest
                using A = src::Act;
                for (auto k :
                     {A::Teleport, A::Hurt, A::Heal, A::Health, A::Infect, A::Strip, A::Freeze, A::Fade, A::Camera})
                    if (a.what == k) Obey(a, {id}, *g_guests[id].game);
            };
            g.game->Start();
        }
        if (g.body != body) {
            g.body = body;
            spawn();
            continue;
        }
        void* const root = At<void*>(body, off::RootComponent);
        if (!root) continue;
        const Vec3 c = At<Transform>(root, off::ComponentToWorld).pos;
        src::Player p;
        p.feet = InMap(c, -kHalf);
        p.eye = InMap(c, kEye);
        p.look = LookOf(body);
        if (p.feet.z < w.scene->lo.z - 300) {
            spawn();
            continue;
        }
        g.game->Tick(dt, p);
        Forces(*g.game, {id}, all);
        for (auto& s : g.game->st) s.dirty = false;
    }
}

static void MoveParts() {
    World& w = *g_world;
    for (auto& s : w.shapes)
        if (s.ent >= 0 && w.game->st[s.ent].dirty) {
            Place(s);
            if (w.shared) w.moved.insert(s.ent);
        }
    for (auto& s : w.game->st) s.dirty = false;
}

static std::pair<std::wstring, std::wstring> Task(const src::Player& p) {
    src::Game& g = *g_world->game;
    std::wstring title;
    if (g.StepCount()) {
        title = g.Done() || g.Extracting()
                    ? L"EXTRACTION"
                    : L"OBJECTIVE " + std::to_wstring(g.StepNumber()) + L" OF " + std::to_wstring(g.StepCount());
        if (!g.Done())
            if (const auto h = Heading(p); !h.empty()) title += L"   " + h;
    }
    return {title, Wide(g.ObjectiveText())};
}

static std::string Narrow(const std::wstring& w) {
    std::string s(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr);
    std::replace_if(s.begin(), s.end(), [](char c) { return c == '\n' || c == '\t'; }, ' ');
    return s;
}

static bool Living(int id) {
    const auto it = g_health.find(id);
    return it == g_health.end() || it->second > 0;
}

static void Run(double dt, const src::Player& me) {
    World& w = *g_world;
    if (!w.shared) {
        w.game->Tick(dt, me);
        Forces(*w.game, w.ids, {});
        MoveParts();
        Others(dt);
        return;
    }
    const auto all = Joined();
    std::erase_if(g_guests, [&](auto& g) { return !all.count(g.first); });
    for (size_t k = 1; k < w.ids.size(); ++k)
        if (!g_guests.count(w.ids[k]) || !g_guests[w.ids[k]].ready) w.ids[k] = 0;
    std::vector<src::Player> players(w.ids.size());
    for (auto& p : players) p.alive = false;
    players[0] = me;
    players[0].alive = me.alive && Living(kHost);
    const bool shot = std::exchange(g_shots, 0) > 0;
    for (auto& [id, body] : all) {
        Guest& g = g_guests[id];
        if (!g.ready || !body) continue;
        size_t k = std::find(w.ids.begin() + 1, w.ids.end(), id) - w.ids.begin();
        if (k == w.ids.size()) k = std::find(w.ids.begin() + 1, w.ids.end(), 0) - w.ids.begin();
        if (k == w.ids.size()) {
            w.ids.push_back(id);
            players.emplace_back();
        }
        w.ids[k] = id;
        void* const root = At<void*>(body, off::RootComponent);
        if (!root) continue;
        const Vec3 c = At<Transform>(root, off::ComponentToWorld).pos;
        src::Player& p = players[k];
        p = {};
        p.feet = InMap(c, -kHalf);
        p.eye = InMap(c, kEye);
        p.look = LookOf(body);
        p.alive = Living(id);
        if (g.body != body || p.feet.z < w.scene->lo.z - 300) {
            g.body = body;
            const auto s = Start();
            Send(body, Standing(s.first), -s.second);
            p.alive = false;
            continue;
        }
        p.keys = g.keys & 0xff;
        p.useHeld = g.keys & 0x100;
        p.use = p.useHeld && !g.useWas;
        g.useWas = p.useHeld;
        if ((shot && (g.keys & src::kAttack)) || std::exchange(g.swing, false)) {
            const double far1 = shot ? 20000 : 230;
            const Vec3 eye = ToWorld(p.eye),
                       end{eye.x + p.look.x * far1, eye.y - p.look.y * far1, eye.z + p.look.z * far1};
            float t;
            Trace(eye, end, t);
            p.attack = true;
            p.reach = float((far1 * t + 15) / w.scene->scale);
            p.damage = shot ? 45.f : 60.f;
            p.kind = shot ? 2 : 128;
        }
    }
    for (auto& [id, what] : std::exchange(g_picks, {}))
        for (size_t k = 0; k < w.ids.size(); ++k)
            if (w.ids[k] == id) w.game->Pick(int(k), what);
    w.game->Tick(dt, players);
    Forces(*w.game, w.ids, all);
    MoveParts();
    Herd();
    static double filmAt;
    if (!g_films.empty() && Now() > filmAt) {
        filmAt = Now() + 0.03;
        for (auto& [id, ent] : g_films)
            if (w.game->st[ent].dirty || w.moved.count(ent)) Do(FilmLine(id, ent));
    }
    for (size_t k = 1; k < w.ids.size(); ++k)
        if (const int id = w.ids[k]) {
            const auto [title, line] = Task(players[k]);
            const std::string t = "h\t" + Narrow(title) + "\t" + Narrow(line) + "\t" + w.game->Prompt(int(k));
            if (auto& was = g_guests[id].hud; t != was) Tell(id, was = t);
        }
    MailRun();
    if (w.again) Again();
}

static Vec3 Camera(Vec3 other) {
    void* pc = At<void*>(g_char, off::PawnController);
    void* f = pc ? Fn<void* (*)(void*, uint64_t)>(off::FindFunction)(pc, Name("GetPlayerViewPoint")) : nullptr;
    if (!f) return other;

    struct {
        Vec3 at, turn;
    } v{other, {}};

    Virt<void (*)(void*, void*, void*)>(pc, off::VtProcessEvent)(pc, f, &v);
    return v.at;
}

static Vec3 Turned(const Vec3& v, const Vec3& rot) {
    const double d = 3.14159265358979 / 180, sp = sin(rot.x * d), cp = cos(rot.x * d), sy = sin(rot.y * d),
                 cy = cos(rot.y * d), sr = sin(rot.z * d), cr = cos(rot.z * d);
    return {v.x * cp * cy + v.y * (sr * sp * cy - cr * sy) - v.z * (cr * sp * cy + sr * sy),
            v.x * cp * sy + v.y * (sr * sp * sy + cr * cy) + v.z * (cy * sr - cr * sp * sy),
            v.x * sp - v.y * sr * cp + v.z * cr * cp};
}

// keeps the sky behind everything and hides what the map says you can't see from here
static void Sight(const Vec3& eye) {
    World& w = *g_world;
    const src::Scene& m = *w.scene;
    auto pose = [](void* c, const Vec3& at, const Vec3& rot) {
        Fn<void (*)(void*, const Vec3*, const Vec3*, bool, void*, uint8_t)>(off::SetWorldPose)(c, &at, &rot, false,
                                                                                               nullptr, 1);
    };
    for (auto& s : w.shapes)
        if (s.sky && s.draw) {
            const Vec3 at = s.ent < 0 ? w.origin : s.pos;
            const double k = src::kFar;
            pose(s.draw, {eye.x + (at.x - eye.x) * k, eye.y + (at.y - eye.y) * k, eye.z + (at.z - eye.z) * k}, s.rot);
        }
    if (m.skyBox >= 0 && w.shapes[m.skyBox].draw) pose(w.shapes[m.skyBox].draw, eye, {});

    if (m.sees.empty()) return;
    const double now = Now();
    int in = m.clusterAt(InMap(eye, 0));
    if (in >= 0)
        w.clusterAt = now;
    else if (now - w.clusterAt < 0.5)
        in = w.cluster;  // the camera brushes a wall
    if (in == w.cluster && now < w.sightAt) return;
    w.cluster = in;
    w.sightAt = now + 0.2;
    for (auto& s : w.shapes) {
        if (!s.draw || s.sky || s.part == m.skyBox) continue;
        const src::Part& p = m.parts[s.part];
        auto same = [](const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
        if (s.ent >= 0 && !(same(s.inAt, s.pos) && same(s.inRot, s.rot))) {
            s.inAt = s.pos;
            s.inRot = s.rot;
            s.in.clear();
            F3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
            for (int i = 0; i < 8; ++i) {
                const Vec3 c = Turned(m.P({i & 1 ? p.hi.x : p.lo.x, i & 2 ? p.hi.y : p.lo.y, i & 4 ? p.hi.z : p.lo.z}), s.rot);
                const F3 at = InMap({s.pos.x + c.x, s.pos.y + c.y, s.pos.z + c.z}, 0);
                lo = {std::min(lo.x, at.x), std::min(lo.y, at.y), std::min(lo.z, at.z)};
                hi = {std::max(hi.x, at.x), std::max(hi.y, at.y), std::max(hi.z, at.z)};
            }
            if (p.lo.x <= p.hi.x) m.clustersIn(lo, hi, s.in);
        }
        const bool see = m.Sees(in, s.ent < 0 ? p.in : s.in);
        if (see) s.seenAt = now;
        if (see != s.away || (!see && now - s.seenAt < 0.5)) continue;
        s.away = !see;
        if (s.shown) Fn<void (*)(void*, bool, bool)>(off::SetVisibility)(s.draw, see, false);
    }
}

static void Play(void*, const Vec3&, double dt) {
    World& w = *g_world;
    const bool passive = w.shared && g_api->joined();
    const double k = 1 / w.scene->scale;
    const Vec3 c = CharAt();
    src::Player p;
    p.feet = InMap(c, -kHalf);
    p.eye = InMap(c, kEye);
    p.look = LookOf(g_char);
    const bool use = Down('E');
    p.useHeld = use;
    p.use = use && !g_useWas;
    g_useWas = use;
    for (auto [vk, bit] : std::initializer_list<std::pair<int, unsigned>>{{'W', src::kForward},
                                                                          {'S', src::kBack},
                                                                          {'A', src::kLeft},
                                                                          {'D', src::kRight},
                                                                          {VK_LBUTTON, src::kAttack},
                                                                          {VK_RBUTTON, src::kAttack2},
                                                                          {VK_SPACE, src::kJump}})
        if (Down(vk)) p.keys |= bit;
    // the game says when a shot leaves the gun or a swing comes down. whatever is first in the way takes it
    const bool shot = g_shots > 0 && (g_guests.empty() || Down(VK_LBUTTON)),
               swing = g_swingAt > 0 && Now() >= g_swingAt;
    if (shot) g_loud = Now();
    if (shot || swing) {
        if (!shot)
            g_swingAt = 0;
        else if (!w.shared)
            g_shots = 0;
        const double far1 = shot ? 20000 : 230;
        const Vec3 eye{c.x, c.y, c.z + kEye},
            end{eye.x + p.look.x * far1, eye.y - p.look.y * far1, eye.z + p.look.z * far1};
        float t;
        Trace(eye, end, t);
        p.attack = true;
        p.reach = float((far1 * t + 15) * k);
        p.damage = shot ? 45.f : 60.f;
        p.kind = shot ? 2 : 128;
    }
    if (p.feet.z < w.scene->lo.z - 300) {  // fell out of the map. far below means the player left it
        if (c.z > w.origin.z + w.scene->lo.z / k - 30000) Spawn();
        p.alive = false;
    }
    if (passive) {
        Unread();
        Glide(dt);
    } else {
        src::Player there = p;
        if (const char* r = g_api->shared("player.replay"); r && !strcmp(r, "path"))
            there.feet = there.eye = {1e6f, 1e6f, 1e6f};  // a recorded run only shows: it sets nothing off
        Run(dt, there);
    }
    Listen(p.eye, p.look);
    Small();
    MoveShards(dt);
    LightPlayer(p.eye, p.look, c, dt);
    Sight(Camera({c.x, c.y, c.z + kEye}));
    static double coverAt;
    if (Now() >= coverAt) {
        coverAt = Now() + 1;
        CoverLevel(true);
    }
    static double hudAt;
    if (Now() < hudAt) return;
    hudAt = Now() + 0.1;
    if (passive) {
        ShowText(g_hud ? g_farTitle : L"", g_hud ? g_farLine : L"", g_farPrompt);
        return;
    }
    const auto [title, line] = Task(p);
    ShowText(g_hud ? title : L"", g_hud ? line : L"", Wide(w.game->Prompt()));
}

static void (*oShot)(void*, void*, void*, void*);
static void (*oSwing)(void*, void**);

static void hkShot(void* self, void* a, void* b, void* c) {
    static int said;
    if (said++ < 1) Log("a shot was seen");
    ++g_shots;
    oShot(self, a, b, c);
}

static void hkSwing(void* self, void** payload) {
    oSwing(self, payload);
    void* mesh = payload ? *payload : nullptr;
    void* who = mesh ? At<void*>(mesh, 0xa8) : nullptr;  // the component's owner
    if (!who || !g_char) return;
    if (who != g_char) {
        for (auto& [id, g] : g_guests) g.swing |= g.body == who;
        return;
    }
    static int said;
    if (said++ < 1) Log("a swing was seen");
    static double last;
    if (Now() - last > 0.2) {
        last = Now();
        g_swingAt = Now() + 0.06;
    }
}

static bool Ready() {  // true once the map stands
    if (g_load == 3) {
        g_load = 0;
        ShowText(L"", L"", L"");
        Log("load failed: %s", g_loadError.c_str());
        Say(L"Could not load that map: " + Wide(g_loadError) + L".");
    }
    if (g_load == 2) {
        g_load = 0;
        if (!g_loadNote.empty()) {
            Log("%s", g_loadNote.c_str());
            Say(Wide(g_loadNote));
        }
        if (!g_on)
            g_loaded.reset();
        else if (!Begin())
            Say(L"Could not build the map in this level.");
    }
    if (!g_on || !g_world) return false;
    if (g_world->ready) return true;
    Build();
    return false;
}

using MoveFn = void (*)(void*, const Vec3*, float);
static MoveFn oMove;

static void hkMove(void* c, const Vec3* input, float dt) {
    oMove(c, input, dt);
    void *who, *move;
    if (!g_api->player(&who, &move) || move != c) return;
    if (who != g_char) {
        g_char = who;
        g_nobody = false;
        if (g_world && g_world->ready) Spawn();
    }  // a new body after dying
    if (Ready()) Play(c, *input, dt);
}

// on a server that nobody plays on: only the map and those who joined
static void Alone(double dt) {
    g_char = g_api->world();
    g_nobody = true;
    if (!g_char || !Ready()) return;
    World& w = *g_world;
    src::Player far1;
    far1.feet = far1.eye = {1e6f, 1e6f, 1e6f};
    far1.look = {1, 0, 0};
    far1.alive = !w.shared;
    Run(dt, far1);
    MoveShards(dt);
}

// a quarter of the free memory, a texel takes 2/3 of a byte with its mips
static size_t WallTexels() {
    size_t most = 0;
    IDXGIFactory4* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), reinterpret_cast<void**>(&factory)))) return 0;
    IDXGIAdapter1* card = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &card) == S_OK; ++i) {
        IDXGIAdapter3* memory = nullptr;
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if (SUCCEEDED(card->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&memory)))) {
            memory->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info);
            memory->Release();
        }
        card->Release();
        if (info.Budget > info.CurrentUsage) most = std::max(most, size_t(info.Budget - info.CurrentUsage) * 3 / 8);
    }
    factory->Release();
    MEMORYSTATUSEX ram{sizeof ram};
    GlobalMemoryStatusEx(&ram);
    return std::min({most, size_t(ram.ullAvailPhys) * 3 / 8, size_t(900) << 20});
}

static void Load(src::MapFile map, std::vector<std::filesystem::path> content, double scale) {
    try {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        src::Files files;
        for (auto& c : content) files.AddFolder(c);
        src::AddOwnFolder(files, map.file);
        if (const auto f = src::Companion(files, map.file, ".nav")) try {
                g_loadedNav = src::Nav::Load(*f);
            } catch (const std::exception&) {}
        g_loaded = std::make_unique<src::Scene>(
            src::Loader::LoadLit(files, scale, map.file, [&](const char* s) { ShowText(map.name, Wide(s), L""); },
                                 WallTexels(), g_loadedNav ? g_loadedNav->Eyes() : std::vector<src::F3>{}));
        if (const auto f = src::Companion(files, map.file, ".nmo")) try {
                g_loadedNmo = src::LoadNmo(*f);
            } catch (const std::exception&) {
                g_loadNote = "The .nmo file of this map is damaged, so there are no objectives.";
            }
        if (const auto f = src::Companion(files, map.file, "_zones.txt"); f && f->size() < 4000)
            g_loadedZones.assign(f->begin(), f->end());
        if (const auto f = src::Companion(files, map.file, "_english.txt")) try {
                g_loadedWords = src::LoadWords(*f);
            } catch (const std::exception&) {}
        g_load = 2;
    } catch (const std::exception& e) {
        g_loadError = e.what();
        g_loaded.reset();
        g_load = 3;
    }
}

static void Open(const src::MapFile& m) {
    if (g_load) {
        Say(L"A map is still loading.");
        return;
    }
    g_loadedNmo.reset();
    g_loadedNav.reset();
    g_loadedWords.clear();
    g_loadedZones.clear();
    g_loadError.clear();
    g_loadNote.clear();
    g_loadName = m.name;
    g_load = 1;
    Log("loading %ls", m.name.c_str());
    if (!g_api->joined()) Say(L"Loading " + m.name + L"...");
    ShowText(m.name, L"Loading", L"");
    std::thread(Load, m, g_lib.content, g_api->joined() ? g_follow.scale : g_scale).detach();
}

static void FindMaps() {  // maps of other mods first: on a server, those are the ones everybody has the same
    std::vector<std::filesystem::path> mods;
    g_api->mods(g_self, &mods, [](void* p, const wchar_t*, const wchar_t* folder, bool) {
        static_cast<std::vector<std::filesystem::path>*>(p)->push_back(std::filesystem::path(folder) / L"maps");
    });
    std::erase_if(mods, [](auto& p) {
        std::error_code e;
        return !std::filesystem::is_directory(p, e);
    });
    g_lib = src::FindLibrary(src::SteamCommon(), std::filesystem::path(g_dir) / L"maps", mods);
}

static bool OpenNamed(const std::string& name) {
    FindMaps();
    for (auto& m : g_lib.maps)
        if (!_stricmp(Plain(m.name).c_str(), name.c_str())) {
            Open(m);
            return true;
        }
    Say(L"You do not have the map " + Wide(name) + L".");
    Log("no map %s", name.c_str());
    return false;
}

static void Follow() {
    void* const here = g_api->world();
    if (!g_on || g_load || !here) return;
    if (!g_char) g_char = here;
    if (!g_api->joined()) return;
    const char *n = g_api->shared("all.map.name"), *at = g_api->shared("all.map.origin"),
               *k = g_api->shared("all.map.scale"), *one = g_api->shared("all.map.shared");
    if (!n || !at || !k || !one) {
        if (g_world) Remove(false);
        g_follow = {};
        return;
    }
    const std::string all = std::string(n) + "\n" + at + "\n" + k + "\n" + one;
    if (all == g_follow.asked) return;
    Vec3 o{};
    double s = 0;
    const bool good = sscanf_s(at, "%lf %lf %lf", &o.x, &o.y, &o.z) == 3 && sscanf_s(k, "%lf", &s) == 1 &&
                      std::abs(o.x) < 1e7 && std::abs(o.y) < 1e7 && std::abs(o.z) < 1e7 && s >= 1 && s <= 5;
    g_follow = {all, o, s, *one == '1'};
    if (good) OpenNamed(n);
}

// source-maps.list: the maps that came with mods, a line each. source-maps.load: builds one by name, returns nothing
// on failure. the forward source-maps.changed says that the list changed, also when this mod goes off
static std::set<std::string> g_offered;

static void Offer(bool on = true) {
    std::set<std::string> now;
    if (on)
        g_api->mods(g_self, &now, [](void* p, const wchar_t*, const wchar_t* folder, bool) {
            if (folder == g_dir) return;  // what players put in there themselves, which others lack
            std::error_code e;
            for (std::filesystem::directory_iterator i(std::filesystem::path(folder) / L"maps", e), end; !e && i != end;
                 i.increment(e))
                if (!_wcsicmp(i->path().extension().c_str(), L".bsp"))
                    static_cast<std::set<std::string>*>(p)->insert(Plain(i->path().stem().wstring()));
        });
    if (now == g_offered) return;
    const auto before = std::exchange(g_offered, std::move(now));
    if (const std::string n = g_world ? Plain(g_world->name) : ""; before.count(n) && !g_offered.count(n))
        if (on && !g_api->joined()) Remove(true);  // the mod it came with is off
    g_api->forward(g_self, "source-maps.changed", "");
}

static const char* NativeList(const char*, const char*) {
    static std::string r;
    r.clear();
    for (auto& n : g_offered) r += (r.empty() ? "" : "\n") + n;
    return r.c_str();
}

static const char* NativeLoad(const char*, const char* name) {
    return !g_api->joined() && g_api->world() && !g_load && OpenNamed(name) ? "1" : nullptr;
}

static const char* NativePick(const char*, const char* text) {  // player, class or nothing to close
    char* end;
    const int id = strtol(text, &end, 10);
    if (g_picks.size() < 64) g_picks.emplace_back(id, *end == ' ' ? end + 1 : "");
    return "1";
}
static const char* NativeKey(const char*, const char* text) {  // player, key, 1 or 0: from the server script
    int id = 0, down = 0;
    char key[32]{};
    if (sscanf_s(text, "%d %31s %d", &id, key, 32, &down) != 3 || !g_guests.count(id)) return nullptr;
    static const std::map<std::string, unsigned> bits{{"W", src::kForward},
                                                      {"S", src::kBack},
                                                      {"A", src::kLeft},
                                                      {"D", src::kRight},
                                                      {"E", 0x100},
                                                      {"LeftMouseButton", src::kAttack},
                                                      {"SpaceBar", src::kJump},
                                                      {"RightMouseButton", src::kAttack2}};
    if (const auto it = bits.find(key); it != bits.end())
        g_guests[id].keys = down ? g_guests[id].keys | it->second : g_guests[id].keys & ~it->second;
    return "1";
}

static void Publish() { menu::Show(g_api, g_self, g_menu, g_menu.title); }

static bool Command(const std::wstring& raw) {
    const std::wstring t = menu::Trim(raw);
    if (t.empty() || (t[0] != L'!' && t[0] != L'/')) return false;
    const auto sp = t.find(L' ');
    const std::wstring cmd = menu::Lower(t.substr(1, sp == t.npos ? t.npos : sp - 1)),
                       typed = sp == t.npos ? L"" : menu::Trim(t.substr(sp)), arg = menu::Lower(typed);
    const bool play = g_world && g_world->ready;
    if ((cmd == L"bsp" || cmd == L"nmrih1") && g_api->joined()) return false;  // the server decides, see UC_SAY
    if (cmd == L"objective" || cmd == L"next" || cmd == L"restart" || cmd == L"spawn") {
        if (!play) {
            Say(L"Load a map with !bsp first.");
            return true;
        }
        if (g_api->joined() && cmd != L"objective") {
            g_api->say(g_self, (L"/source-maps-ready " + Wide(Plain(g_world->name))).c_str());
            return true;
        }
        if (cmd == L"spawn")
            Spawn();
        else if (cmd == L"restart") {
            Again();
            Say(L"Map restarted.");
        } else if (cmd == L"next") {
            if (!g_world->game->Complete()) Say(L"There is no objective to skip.");
        } else {
            const auto o = Wide(g_world->game->ObjectiveText());
            Say(o.empty() ? L"This map has no objective now." : o);
        }
        return true;
    }
    if (cmd != L"bsp" && cmd != L"nmrih1") return false;
    if (!g_api->world()) {
        Say(L"Start a map first.");
        return true;
    }
    if (arg == L"off") {
        if (g_world)
            Remove(true);
        else
            Say(L"No map is loaded.");
        return true;
    }
    FindMaps();
    if (g_lib.maps.empty()) {
        Say(L"No maps found. Install No More Room in Hell, or put .bsp files in the mod's maps folder.");
        return true;
    }
    if (!arg.empty()) {
        std::error_code ec;
        if (const std::filesystem::path f = typed;
            // from a player here only, and no other computer: asking one tells it who we are
            !g_answer && f.is_absolute() && !f.native().starts_with(L"\\\\") && !f.native().starts_with(L"//") &&
            menu::Lower(f.extension().wstring()) == L".bsp" && std::filesystem::exists(f, ec)) {
            src::KnowFolder(std::filesystem::path(g_dir) / L"maps", f.parent_path());
            Open({f.stem().wstring(), f});
            return true;
        }
        for (int pass = 0; pass < 2; ++pass)
            for (auto& m : g_lib.maps)
                if (const auto n = menu::Lower(m.name); pass ? n.find(arg) != n.npos : n == arg) {
                    Open(m);
                    return true;
                }
        Say(L"Map '" + typed + L"' was not found.");
        return true;
    }
    if (g_answer || g_nobody) {
        Say(L"bsp <name>, bsp off");
        std::wstring all;
        for (auto& n : g_offered) all += (all.empty() ? L"" : L", ") + Wide(n);
        if (!all.empty()) Say(all);
        return true;
    }
    g_menu = {};
    g_menu.title = L"NMRiH 1 maps";
    g_menu.open = true;
    for (auto& m : g_lib.maps)
        g_menu.items.push_back({m.name + (g_world && g_world->name == m.name ? L" (Current)" : L""), true});
    Publish();
    return true;
}

static void Draw(Gdiplus::Graphics& g, int width) {
    using namespace Gdiplus;
    std::lock_guard l(g_textLock);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAlias);
    // same place and look as the game's own objectives
    auto text = [&](const std::wstring& s, const wchar_t* face, float x, float y, float w, float size, Color c,
                    StringAlignment al) {
        if (s.empty()) return 0.f;
        FontFamily f(face);
        StringFormat sf;
        sf.SetAlignment(al);
        GraphicsPath p;
        p.AddString(s.c_str(), -1, &f, FontStyleBold, size, RectF(x, y, w, 300), &sf);
        Pen o(Color(170, 0, 0, 0), 3);
        o.SetLineJoin(LineJoinRound);
        g.DrawPath(&o, &p);
        SolidBrush b(c);
        g.FillPath(&b, &p);
        RectF r;
        p.GetBounds(&r);
        return r.Y + r.Height - y;
    };
    const float x = width - 577.f;
    if (!g_title.empty()) {
        text(g_title, L"Consolas", x - 5, 830, 560, 27, Color(255, 255, 255, 255), StringAlignmentNear);
        Pen red(Color(200, 120, 20, 20), 1.5f);
        g.DrawLine(&red, x, 865.f, x + 330, 865.f);
    }
    if (!g_line.empty()) {
        SolidBrush mark(Color(255, 215, 20, 20));
        g.FillEllipse(&mark, x + 14, 879.f, 18.f, 11.f);
        text(g_line, L"Consolas", x + 36, 872, 500, 21, Color(255, 255, 255, 255), StringAlignmentNear);
    }
    // drawn like the game's own, which only knows its own things
    const size_t one = g_prompt.find(L'|'), two = one == g_prompt.npos ? one : g_prompt.find(L'|', one + 1);
    if (two == g_prompt.npos) return;
    auto caps = [](std::wstring s) {
        if (!s.empty()) CharUpperBuffW(s.data(), DWORD(s.size()));
        return s;
    };
    const std::wstring title = caps(g_prompt.substr(0, one)), how = g_prompt.substr(one + 1, two - one - 1),
                       action = caps(g_prompt.substr(two + 1));
    const float left = width / 2.f + 24;
    float y = 582;
    const Color white(255, 255, 255, 255);
    if (!title.empty()) {
        text(title, L"Consolas", left - 3, y, 500, 20, white, StringAlignmentNear);
        Pen line(Color(150, 130, 130, 130), 1);
        const PointF bend[] = {{left - 26, y + 48}, {left - 3, y + 25}, {left + 100, y + 25}};
        g.DrawLines(&line, bend, 3);
        y += 38;
    }
    if (!how.empty()) {
        const float size = 23;
        SolidBrush cap(white), ink(Color(255, 10, 10, 10)), worn(Color(150, 120, 120, 120));
        g.FillRectangle(&cap, left, y, size, size);
        for (unsigned k = 0, r = 7; k < 26; ++k) {
            r = r * 1103515245u + 12345u;
            const float a = float(r >> 16 & 1023) / 1023 * (size - 2), in = float(r >> 26 & 3) / 2;
            const bool low = k & 1, side = k & 2;
            const float b = low ? size - 1.5f - in : in;
            g.FillRectangle(&worn, left + (side ? b : a), y + (side ? a : b), 1.5f, 1.5f);
        }
        FontFamily f(L"Consolas");
        StringFormat mid;
        mid.SetAlignment(StringAlignmentCenter);
        mid.SetLineAlignment(StringAlignmentCenter);
        GraphicsPath letter;
        letter.AddString(L"E", 1, &f, FontStyleBold, 16, RectF(left, y + 1, size, size), &mid);
        g.FillPath(&ink, &letter);
        if (how[0] == L'H') {
            const PointF arrow[] = {{left + size / 2 - 5, y - 11}, {left + size / 2 + 5, y - 11}, {left + size / 2, y - 6}};
            g.FillPolygon(&cap, arrow, 3);
            const float x0 = left - 3.5f, y0 = y - 3.5f, w = size + 7;
            Pen rest(Color(140, 120, 120, 120), 2), done(white, 2.5f);
            g.DrawRectangle(&rest, x0, y0, w, w);
            // clockwise from the top middle
            const PointF at[] = {{x0 + w / 2, y0}, {x0 + w, y0}, {x0 + w, y0 + w}, {x0, y0 + w}, {x0, y0}, {x0 + w / 2, y0}};
            float to = std::clamp(float(_wtoi(how.c_str() + 1)) / 100, 0.f, 1.f) * 4 * w;
            for (int k = 0; k < 5 && to > 0; ++k) {
                const float dx = at[k + 1].X - at[k].X, dy = at[k + 1].Y - at[k].Y, n = std::abs(dx) + std::abs(dy),
                            p = std::min(1.f, to / n);
                g.DrawLine(&done, at[k].X, at[k].Y, at[k].X + dx * p, at[k].Y + dy * p);
                to -= n;
            }
        }
    }
    text(action, L"Consolas", how.empty() ? left - 3 : left + 33, y + 2, 500, 18, white, StringAlignmentNear);
}

static DWORD WINAPI Hud(void*) {
    overlay::Run(
        L"UnchainedSourceMaps",
        [] {
            std::lock_guard l(g_textLock);
            return !g_title.empty() || !g_line.empty() || !g_prompt.empty();
        },
        [] {
            std::lock_guard l(g_textLock);
            return std::exchange(g_textDirty, false);
        },
        Draw);
    return 0;
}

static void Settings() {
    g_scale = std::clamp(g_api->setting(g_self, "MapScale", 2.2), 1.0, 5.0);
    g_bright = g_api->setting(g_self, "Brightness", 1);
    g_worldLight = g_api->setting(g_self, "WorldLight", 0.2);
    g_playerLight = g_api->setting(g_self, "PlayerLight", 1);
    g_hud = g_api->setting(g_self, "ShowHud", 1) != 0;
    g_volume = g_api->setting(g_self, "Volume", 0.6);
    g_zombies = std::clamp(int(g_api->setting(g_self, "Zombies", 120)), 0, 120);
    if (g_world)
        for (auto& [id, mid] : g_world->mids)
            if (mid) Light(mid, g_world->scene->materials[id]);
}

bool Load(const UnchainedApi* api, void* self) {
    g_api = api;
    g_self = self;
    g_dir = api->folder(self);
    CreateDirectoryW((g_dir + L"\\maps").c_str(), nullptr);
    CreateThread(nullptr, 0, Hud, nullptr, 0, nullptr);
    const auto &m = off::ControlledCharacterMove, &shot = off::WeaponTrace, &swing = off::MeleeTraceBegin;
    if (!api->hook(self, shot.vtable, shot.offset, shot.expected, (void*)hkShot, (void**)&oShot) ||
        !api->hook(self, swing.vtable, swing.offset, swing.expected, (void*)hkSwing, (void**)&oSwing))
        Log("weapons could not be followed: nothing will break");
    const auto& step = off::PerformMovement;
    if (!api->hook(self, step.vtable, step.offset, step.expected, (void*)hkPerform, (void**)&oPerform))
        Log("no ladders: the game has changed");
    return api->hook(self, m.vtable, m.offset, m.expected, (void*)hkMove, (void**)&oMove);
}

bool Event(int event, intptr_t arg) {
    switch (event) {
        case UC_ENABLE:
            g_on = true;
            Settings();
            g_api->add_native(g_self, "source-maps.list", NativeList);
            g_api->add_native(g_self, "source-maps.load", NativeLoad);
            g_api->add_native(g_self, "source-maps.key", NativeKey);
            g_api->add_native(g_self, "source-maps.pick", NativePick);
            Offer();
            return false;
        case UC_MODS:
            if (g_on) Offer();
            return false;
        case UC_DISABLE:
            g_on = false;
            g_menu.open = false;
            Publish();
            Remove(true);
            Offer(false);
            return false;
        case UC_SETTINGS:
            Settings();
            return false;
        case UC_LEVEL:
            g_menu.open = false;
            Publish();
            Quiet();
            g_read = 0;
            g_world.reset();
            g_guests.clear();
            g_offLadder.clear();
            g_follow = {};
            Share();
            g_char = nullptr;
            g_nobody = false;
            ShowText(L"", L"", L"");
            return false;  // its objects go with the level
        case UC_PANEL_LOST:
            g_menu.open = false;
            return false;
        case UC_TICK:
            Follow();
            return false;
        case UC_FRAME:
            Alone(*reinterpret_cast<const float*>(arg));
            return false;
        case UC_SAY: {
            const auto& say = *reinterpret_cast<const UnchainedSay*>(arg);
            const std::wstring t = say.text, key = L"/source-maps-ready ";
            if (const std::wstring l = menu::Lower(t.substr(0, 5)) + L" ";
                g_on && say.client != 1 && (l.starts_with(L"!bsp ") || l.starts_with(L"/bsp "))) {
                g_answer = say.client;
                if (Admin(say.client))
                    Command(t);
                else
                    Say(L"Admins only");
                g_answer = 0;
                return true;
            }
            if (!t.starts_with(key)) return false;
            if (g_world && g_world->ready && say.client != 1 && Plain(t.substr(key.size())) == Plain(g_world->name)) {
                g_guests[say.client] = {};
                g_guests[say.client].ready = true;
                Log("player %d has built the map", say.client);
            }
            return true;
        }
        case UC_CHAT:
            return g_on && Command(reinterpret_cast<const wchar_t*>(arg));
        case UC_KEY: {
            const int d = menu::Digit(int(arg));
            if (!g_on || d < 0) return false;
            const int r = g_menu.Press(d);
            if (r == menu::Menu::Closed) return false;
            if (r >= 0) {
                g_menu.open = false;
                Publish();
                Open(g_lib.maps[size_t(r)]);
                return true;
            }
            Publish();
            return true;
        }
    }
    return false;
}
}

#include "sdk/native.h"
UNCHAINED_NATIVE(feature_maps)
