// what the map does to players, zombies and items. part of mod.cpp
// the host runs the map. joined pcs get lines of text about what moved and what to show
#pragma once

using src::Act;
using Ids = std::vector<int>;  // the player behind each number the map uses. 0 nobody

constexpr int kHost = 1;
constexpr float kTextSize = 1.5f;

static std::string Fmt(const char* f, ...) {
    char b[600];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    return b;
}

static std::vector<std::string> Split(const std::string& s, char by) {
    std::vector<std::string> v(1);
    for (char c : s)
        if (c == by)
            v.emplace_back();
        else
            v.back() += c;
    return v;
}

static const char* Do(const std::string& line) { return g_api->call_native(g_self, "source-maps.do", line.c_str()); }

static Vec3 ToWorld(F3 p) {
    const Vec3 q = g_world->scene->P(p), &o = g_world->origin;
    return {o.x + q.x, o.y + q.y, o.z + q.z};
}

static F3 ToMap(const Vec3& p) { return InMap(p, 0); }

static std::map<int, std::string> g_mail;  // to joined players, sent a few times a second

static void Tell(int id, const std::string& line) {
    if (id != kHost && id > 0)
        g_mail[id] += line + "\n";
    else if (id < 0)
        for (auto& [k, g] : g_guests)
            if (g.ready) g_mail[k] += line + "\n";
}

// ---- sound
struct Noise {
    F3 at;
    float loud, radius;
};

static std::map<int, Noise> g_noises;
static F3 g_ear, g_earLook{1, 0, 0};

static std::pair<float, float> Heard(const Noise& n) {
    if (n.radius <= 0) return {n.loud, 0.f};
    const F3 d = n.at - g_ear;
    const float l = src::Len(d), k = std::max(0.f, 1 - l / n.radius);
    const float side = l > 1 ? (d.x * g_earLook.y - d.y * g_earLook.x) / l : 0;
    return {n.loud * k * std::sqrt(k), side * 0.8f};
}

static void PlayFile(int key, const std::string& name, const std::vector<src::Bytes>& any, Noise n, bool once) {
    if (g_volume <= 0 || any.empty() || g_nobody) return;
    const auto [loud, pan] = Heard(n);
    if (once && loud <= 0.01f) return;
    const size_t k = std::rand() % any.size();
    g_mixer.Play(key, name + "#" + std::to_string(k), any[k], loud, pan, once);
    g_noises[key] = n;
}

static void PlayNamed(int key, const std::string& name, Noise n, bool once) {
    if (const auto it = g_world->scene->files.find(name); it != g_world->scene->files.end())
        PlayFile(key, name, it->second, n, once);
}

static void PlayHit(const std::string& what, F3 at) {
    static int turn;
    if (const auto it = g_world->scene->sounds.find(what); it != g_world->scene->sounds.end())
        PlayFile(2000000 + ++turn % 24, what, it->second, {at, 0.7f, 1500}, true);
}

static void Listen(F3 ear, F3 look) {
    g_ear = ear;
    const float l = std::max(0.05f, std::hypot(look.x, look.y));
    g_earLook = {look.x / l, look.y / l, 0};
    std::erase_if(g_noises, [](auto& n) { return !g_mixer.Has(n.first); });
    for (auto& [k, n] : g_noises) {
        const auto [loud, pan] = Heard(n);
        g_mixer.Set(k, loud, pan);
    }
    g_mixer.Tick(float(g_volume));
}

// ---- text and shaking, for the player here
static std::map<std::string, double> g_texts;

static void WriteText(const std::string& name, const std::string& text, float x, float y, float size, uint32_t rgb,
                      float seconds) {
    const std::wstring n = L"source-maps." + Wide(name);
    g_api->hud(g_self, n.c_str(), text.empty() ? nullptr : Wide(text).c_str(), x, y, size, rgb);
    if (text.empty())
        g_texts.erase(name);
    else
        g_texts[name] = Now() + seconds;
}

static struct {
    double until = 0, force = 0, long1 = 1;
    Vec3 last{};
} g_quake;

static void Quake(double force, double seconds) {
    g_quake.force = force;
    g_quake.long1 = std::max(0.1, seconds);
    g_quake.until = Now() + seconds;
}

static void Small() {  // every frame, on every pc
    for (auto it = g_texts.begin(); it != g_texts.end();)
        if (Now() > it->second) {
            g_api->hud(g_self, (L"source-maps." + Wide(it->first)).c_str(), nullptr, 0, 0, 0, 0);
            it = g_texts.erase(it);
        } else
            ++it;
    auto& q = g_quake;
    const double left = q.until - Now();
    if (left <= 0 && !q.last.x && !q.last.y) return;
    if (void* pc = g_char && !g_nobody ? At<void*>(g_char, off::PawnController) : nullptr) {
        const double k = left > 0 ? q.force * 2.5 * std::min(1.0, left / q.long1 * 2) : 0;
        const Vec3 now{k * std::sin(Now() * 47), k * std::cos(Now() * 39) * 0.7, 0};
        auto& r = At<Vec3>(pc, off::ControlRotation);
        r.x += now.x - q.last.x;
        r.y += now.y - q.last.y;
        q.last = now;
    }
}

// ---- forces, on the server and on the pc of whoever moves
struct Pull {
    Vec3 push{};  // cm a second. up is an acceleration, like in the old engine
    bool soft = false;
};

static std::map<void*, Pull> g_pulls;

static void Tug(void* body, void* move, double dt) {
    const auto it = g_pulls.find(body);
    if (it == g_pulls.end()) return;
    const Pull& p = it->second;
    auto& v = At<Vec3>(move, off::Velocity);
    auto& mode = At<uint8_t>(move, off::MovementMode);
    if (p.push.x || p.push.y)
        if (void* root = At<void*>(body, off::RootComponent)) {
            const auto& t = At<Transform>(root, off::ComponentToWorld);
            const Vec3 to{t.pos.x + p.push.x * dt, t.pos.y + p.push.y * dt, t.pos.z},
                rot{0, 2 * std::atan2(t.rot[2], t.rot[3]) * 57.29577951, 0};
            Fn<void (*)(void*, const Vec3*, const Vec3*, bool, void*, uint8_t)>(off::SetWorldPose)(root, &to, &rot,
                                                                                                   true, nullptr, 0);
        }
    if (p.push.z > 0) {
        const double lift = p.push.z - 800 * g_world->scene->scale;
        if (mode == 1 && lift > 0) mode = 3;
        if (mode == 3) v.z = std::min(v.z + (lift + 980) * dt, p.push.z);
    } else if (p.push.z < 0 && mode == 3)
        v.z += p.push.z * dt;
    if (p.soft) v.z = std::max(v.z, -600.0);
}

// ---- things that move
static Shape* ShapeOf(int ent) {
    World& w = *g_world;
    return ent >= 0 && size_t(ent) < w.shapeOf.size() && w.shapeOf[ent] >= 0 ? &w.shapes[w.shapeOf[ent]] : nullptr;
}

static void MakeCopy(int ent, int orig) {  // a mesh for something a template made
    World& w = *g_world;
    if (ShapeOf(ent) || orig < 0 || size_t(orig) >= w.scene->entities.size()) return;
    const auto it = w.keep.find(w.scene->entities[orig].part);
    if (it == w.keep.end() || !w.ready) return;
    if (size_t(ent) >= w.shapeOf.size()) w.shapeOf.resize(ent + 1, -1);
    w.shapeOf[ent] = int(w.shapes.size());
    Shape s;
    s.part = w.scene->entities[orig].part;
    s.ent = ent;
    w.shapes.push_back(s);
    Fill(w.shapes.back(), it->second.batches, it->second.solid, it->second.clip);
    if (g_api->joined())
        Show(w.shapes.back(), w.origin, {}, false, false);
    else
        Place(w.shapes.back());
    Tell(-1, Fmt("m\t%d\t%d", ent, orig));
}

static std::string PoseLine(int ent, const Shape& s) {
    const Vec3& o = g_world->origin;
    return Fmt("p\t%d\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f\t%d", ent, s.pos.x - o.x, s.pos.y - o.y, s.pos.z - o.z,
               s.rot.x, s.rot.y, s.rot.z, int(s.shown) | int(s.blocks) << 1);
}

static void Broke(int ent, bool broken, F3 from) {
    World& w = *g_world;
    const Shape* s = ShapeOf(ent);
    if (!s) return;
    const src::Part& q = w.scene->parts[s->part];
    const src::Entity& e = w.scene->entities[q.entity];
    const src::Pose at{src::Axes({float(-s->rot.x), float(-s->rot.y), float(s->rot.z)}), ToMap(s->pos)};
    PlayHit(e.stuff + (broken ? " break" : " hit"), at * ((q.lo + q.hi) * 0.5f));
    if (broken) Shatter(s->part, at, from);
}

// ---- zombies
struct Zed {
    F3 feet, was;
    F3 home;
    double since = 0, look = 0, dodge = 0, left = 0;
    float side = 1, yaw = 0;
    bool awake = false;
};

static std::map<int, Zed> g_zeds;      // by entity
static std::map<int, float> g_health;  // of players
static bool g_still;
static double g_loud;  // a gun went off

static bool Clear(F3 a, F3 b) {  // b may be inside a body
    float t;
    return !Trace(ToWorld(a), ToWorld(b), t) || (1 - t) * src::Len(b - a) < 40;
}

static void Herd() {  // a few times a second
    static double next;
    World& w = *g_world;
    if (Now() < next || (g_zeds.empty() && Now() < next + 0.4)) return;
    next = Now() + 0.12;
    std::string all = "herd";
    for (auto& [ent, z] : g_zeds) {
        const F3 eye = z.feet + F3{0, 0, 60};
        const src::Player* goal = nullptr;
        float dist = 1e9f;
        for (auto& b : w.game->bodies)
            if (const float d = src::Len(b.p.feet - z.feet); b.p.alive && d < dist) dist = d, goal = &b.p;
        if (goal && !z.awake && Now() > z.look) {
            z.look = Now() + 0.6;
            z.awake =
                w.hunt || dist < 150 || (g_loud > Now() - 1 && dist < 2500) || (dist < 1500 && Clear(goal->eye, eye));
        }
        F3 dir{};
        if (goal && dist > 4000 && !w.hunt) z.awake = false;
        if (goal && z.awake && !g_still) {
            F3 to = goal->feet;
            const bool way = w.nav && w.nav->Next(z.feet, goal->feet, to);
            if (dist < 120 && std::abs(goal->feet.z - z.feet.z) < 60) to = goal->feet;
            dir = {to.x - z.feet.x, to.y - z.feet.y, 0};
            if (!way && dist > 250 && std::abs(goal->feet.z - z.feet.z) > 150) dir = {};
            if (src::Len(z.feet - z.home) > 150 || dist < 250) {
                z.home = z.feet;
                z.left = Now();
            } else if (Now() - z.left > 15) {
                z.left = Now();
                if (F3 at; !Clear(goal->eye, eye) && w.game->Elsewhere(at)) {
                    const Vec3 p = Standing(at);
                    z.feet = at;
                    Do(Fmt("move\t%d\t%.1f\t%.1f\t%.1f", ent, p.x, p.y, p.z));
                }
            }
            // stood still for a while: something is in the way
            if (src::Len(z.feet - z.was) > 14) {
                z.was = z.feet;
                z.since = Now();
            } else if (Now() - z.since > 1.2 && dist > 45) {
                z.since = Now();
                z.dodge = Now() + 0.6;
                z.side = -z.side;
                w.game->Bash(z.feet + F3{0, 0, 36}, dir);
            }
            if (Now() < z.dodge) dir = {dir.x * 0.4f - dir.y * z.side, dir.y * 0.4f + dir.x * z.side, 0};
            if (dir.x || dir.y)
                z.yaw = std::atan2(dist < 90 ? goal->feet.y - z.feet.y : dir.y,
                                   dist < 90 ? goal->feet.x - z.feet.x : dir.x) *
                        57.29578f;
        } else
            z.since = Now();
        const float l = std::hypot(dir.x, dir.y);
        all += Fmt("\n%d\t%.2f\t%.2f\t%.0f", ent, l > 1 ? dir.x / l : 0, l > 1 ? -dir.y / l : 0, -z.yaw);
    }
    const char* r = Do(all);
    if (!r) return;
    std::vector<int> dead;
    for (auto& line : Split(r, '\n')) {
        int id = 0;
        double x, y, z, hp;
        char kind = 0;
        if (sscanf_s(line.c_str(), "%c %d %lf %lf %lf %lf", &kind, 1, &id, &hp, &x, &y, &z) < 3) continue;
        if (kind == 'P' && (hp > 0 || g_health.count(id))) g_health[id] = float(hp);
        if (kind != 'Z' || !g_zeds.count(id)) continue;
        if (hp <= 0)
            dead.push_back(id);
        else {
            g_zeds[id].feet = InMap({x, y, z}, -kHalf);
            w.game->Moved(id, g_zeds[id].feet);
        }
    }
    for (int id : dead) {
        g_zeds.erase(id);
        w.game->Died(id);
    }
}

// ---- cameras the map shows instead of the player's eyes
static std::map<int, int> g_films;  // player, entity

static std::string FilmLine(int id, int ent) {
    const src::Pose p = g_world->game->Where(ent);
    const src::Angles3 a = src::ToAngles(p);
    const Vec3 at = ToWorld(p.t);
    return Fmt("camera\t%d\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f", id, at.x, at.y, at.z, -a.pitch, -a.yaw, a.roll);
}

// ---- the map asks for something
static void Obey(const Act& a, const Ids& ids, src::Game& g) {
    World& w = *g_world;
    if (!w.ready) return;
    const bool joined = g_api->joined();
    std::vector<int> to;
    if (a.who >= 0) {
        if (size_t(a.who) < ids.size() && ids[a.who]) to.push_back(ids[a.who]);
    } else
        for (int id : ids)
            if (id) to.push_back(id);
    const auto each = [&](const std::string& verb, const std::string& rest) {
        if (!joined)
            for (int id : to) Do(verb + "\t" + std::to_string(id) + rest);
    };
    const auto zed = [&](const char* verb, float n) {
        if (g_zeds.count(a.ent)) Do(Fmt("%s\t%d\t%.1f", verb, a.ent, n));
    };
    switch (a.what) {
        case Act::Teleport: {
            if (joined) return;
            if (a.ent >= 0) {
                if (!g_zeds.count(a.ent)) return;
                const Vec3 p = Standing(a.at);
                g_zeds[a.ent].feet = a.at;
                Do(Fmt("move\t%d\t%.1f\t%.1f\t%.1f", a.ent, p.x, p.y, p.z));
                return;
            }
            const auto now = Joined();
            for (int id : to) {
                const auto it = now.find(id);
                void* body = id == kHost ? (g_nobody ? nullptr : g_char) : it == now.end() ? nullptr : it->second;
                if (!body) continue;
                void* move = At<void*>(body, off::CharacterMovement);
                if (a.b == 2) {
                    if (!move) continue;
                    const Vec3 v = w.scene->P(a.v);
                    auto& at = At<Vec3>(move, off::Velocity);
                    at = {at.x + v.x, at.y + v.y, v.z > 0 ? v.z * 0.75 : at.z + v.z};
                    if (v.z > 0 && At<uint8_t>(move, off::MovementMode) == 1) At<uint8_t>(move, off::MovementMode) = 3;
                    Tell(id, Fmt("j\t%.0f\t%.0f\t%.0f", v.x, v.y, v.z));
                } else if (a.b == 1) {
                    const Vec3 p = Standing(a.at), v = move ? At<Vec3>(move, off::Velocity) : Vec3{};
                    void* pc = At<void*>(body, off::PawnController);
                    const Vec3 rot{0, pc ? At<Vec3>(pc, off::ControlRotation).y : 0, 0};
                    Virt<bool (*)(void*, const Vec3*, const Vec3*, bool, bool)>(body, off::VtTeleportTo)(body, &p, &rot,
                                                                                                         false, true);
                    if (move) At<Vec3>(move, off::Velocity) = v;
                } else if (id == kHost)
                    Go(Standing(a.at), -a.a);
                else
                    Send(body, Standing(a.at), -a.a);
            }
            return;
        }
        case Act::Hurt:
            a.ent >= 0 && a.who < 0 ? zed("zhurt", a.a) : each("hurt", Fmt("\t%.1f", a.a));
            return;
        case Act::Heal:
            a.ent >= 0 && a.who < 0 ? zed("zheal", a.a) : each("heal", Fmt("\t%.1f", a.a));
            return;
        case Act::Health:
            a.ent >= 0 && a.who < 0 ? zed("zhealth", a.a) : each("health", Fmt("\t%.1f", a.a));
            return;
        case Act::Fade:
            each("fade", Fmt("\t%02x%02x%02x\t%.2f\t%.2f\t%.2f\t%.2f", int(a.v.x * 255) & 255, int(a.v.y * 255) & 255,
                             int(a.v.z * 255) & 255, a.a, a.b, a.c, a.d));
            return;
        case Act::Shake:
            for (int id : to) id == kHost ? Quake(a.a, a.b) : Tell(id, Fmt("k\t%.2f\t%.2f", a.a, a.b));
            return;
        case Act::Text: {
            size_t wide = 0;
            for (auto& l : Split(a.text, '\n')) wide = std::max(wide, l.size());
            const float half = float(wide) * kTextSize * 0.0024f;
            const float x = a.at.x < 0 ? 0.5f : std::clamp(a.at.x + (a.at.x < 0.45f ? half : 0), 0.f, 1.f),
                        y = a.at.y < 0 ? 0.5f : std::clamp(a.at.y, 0.03f, 0.97f);
            const uint32_t rgb = uint32_t(a.v.x * 255) << 16 | uint32_t(a.v.y * 255) << 8 | uint32_t(a.v.z * 255);
            std::string flat = a.text;
            std::replace(flat.begin(), flat.end(), '\t', ' ');
            std::string sent = flat;
            for (size_t k; (k = sent.find('\n')) != sent.npos;) sent.replace(k, 1, "\x1f");
            for (int id : to)
                if (id == kHost || joined)
                    WriteText(a.name, flat, x, y, kTextSize, rgb, a.a);
                else
                    Tell(id,
                         Fmt("t\t%s\t%.3f\t%.3f\t%x\t%.1f\t", a.name.c_str(), x, y, rgb, a.a) + sent.substr(0, 700));
            return;
        }
        case Act::Sound: {
            const bool amb = g.ents[a.ent].cls == "ambient_generic", once = amb && (g.st[a.ent].flags & 32);
            const int key = amb ? a.ent : a.ent + 1000000;
            PlayNamed(key, a.text, {a.at, a.a, a.b}, once);
            if (w.shared && !joined) {
                const std::string l = Fmt("s\t%d\t%.2f\t%.0f\t%d\t%.0f\t%.0f\t%.0f\t%s", key, a.a, a.b, int(once),
                                          a.at.x, a.at.y, a.at.z, a.text.c_str());
                if (amb && !once) w.playing[key] = l;
                Tell(-1, l);
            }
            return;
        }
        case Act::Quiet:
            g_mixer.Stop(a.ent);
            w.playing.erase(a.ent);
            if (w.shared && !joined) Tell(-1, "q\t" + std::to_string(a.ent));
            return;
        case Act::Explode: {
            const Vec3 p = ToWorld(a.at);
            PlayHit("boom", a.at);
            if (joined) return;
            if (w.shared) Tell(-1, Fmt("e\t%.0f\t%.0f\t%.0f", a.at.x, a.at.y, a.at.z));
            Do(Fmt("boom\t%.0f\t%.0f\t%.0f\t%.2f", p.x, p.y, p.z, std::clamp(a.b / 300, 0.4f, 3.f)));
            return;
        }
        case Act::Npc: {
            if (joined || a.text.find("zombie") == a.text.npos) return;
            const bool kid = a.text.find("kid") != a.text.npos;
            const char* kind = kid || a.text.find("runner") != a.text.npos || a.text.find("turned") != a.text.npos
                                   ? "runner"
                               : a.text.find("crawl") != a.text.npos ? "crawler"
                                                                     : "shambler";
            const Vec3 p = Standing(a.at);
            Zed z;
            z.feet = z.was = z.home = a.at;
            z.left = Now();
            z.yaw = a.a;
            z.since = Now();
            g_zeds[a.ent] = z;
            Do(Fmt("npc\t%d\t%.1f\t%.1f\t%.1f\t%.0f\t%s\t%.2f", a.ent, p.x, p.y, p.z, -a.a, kind, kid ? 0.72 : 1.0));
            return;
        }
        case Act::Gone:
            if (g_zeds.erase(a.ent)) Do("gone\t" + std::to_string(a.ent));
            return;
        case Act::Loot: {
            const Vec3 p = ToWorld(a.at);
            if (!joined)
                Do(Fmt("item\t%.1f\t%.1f\t%.1f\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\t%.0f\t%.2f\t%s", p.x, p.y, p.z,
                       a.v.x, -a.v.y, a.v.z, a.w.x, -a.w.y, a.w.z, a.a, a.b, a.text.c_str()));
            return;
        }
        case Act::Strip:
            each("strip", "");
            return;
        case Act::Freeze:
            each("freeze", Fmt("\t%d", int(a.a > 0)));
            return;
        case Act::FreezeNpcs:
            g_still = a.a > 0;
            return;
        case Act::Infect:
            each("infect", "");
            return;
        case Act::Camera:
            if (joined) return;
            for (int id : to)
                if (a.a > 0) {
                    g_films[id] = a.ent;
                    Do(FilmLine(id, a.ent));
                } else {
                    g_films.erase(id);
                    Do("eyes\t" + std::to_string(id));
                }
            return;
        case Act::Made:
            MakeCopy(a.ent, g.Origin(a.ent));
            return;
        case Act::Restart:
            if (!joined) w.again = true;
            return;
    }
}

static void Quiet() {  // nothing of the map stays behind
    g_mixer.Clear();
    g_noises.clear();
    for (auto& [n, t] : std::exchange(g_texts, {}))
        g_api->hud(g_self, (L"source-maps." + Wide(n)).c_str(), nullptr, 0, 0, 0, 0);
    g_quake.until = 0;
    g_zeds.clear();
    g_films.clear();
    g_pulls.clear();
    g_mail.clear();
    g_health.clear();
    g_still = false;
}

// after every tick of a game: what it does to bodies
static void Forces(src::Game& g, const Ids& ids, const std::map<int, void*>& joined) {
    struct Last {
        std::string pull, feel;
    };

    static std::map<int, Last> last;
    for (size_t k = 0; k < g.bodies.size() && k < ids.size(); ++k) {
        const int id = ids[k];
        if (!id) continue;
        const auto it = joined.find(id);
        void* body = id == kHost ? (g_nobody ? nullptr : g_char) : it == joined.end() ? nullptr : it->second;
        if (!body) continue;
        const auto& b = g.bodies[k];
        const Pull p{g_world->scene->P(b.push), b.noFall};
        if (p.push.x || p.push.y || p.push.z || p.soft)
            g_pulls[body] = p;
        else
            g_pulls.erase(body);
        if (g_api->joined()) continue;
        Last& l = last[id];
        if (const auto t = Fmt("v\t%.0f\t%.0f\t%.0f\t%d", p.push.x, p.push.y, p.push.z, int(p.soft)); t != l.pull) {
            l.pull = t;
            Tell(id, t);
        }
        if (const auto t = Fmt("feel\t%d\t%.2f\t%.2f\t%d", id, std::clamp(b.speed * b.zone, 0.05f, 5.f),
                               std::clamp(b.gravity, 0.05f, 5.f), int(b.god));
            t != l.feel) {
            if (!l.feel.empty() || t != Fmt("feel\t%d\t1.00\t1.00\t0", id)) Do(t);
            l.feel = t;
        }
    }
}

// ---- joined players
static void MailRun() {  // the host's side
    static double next;
    if (Now() < next || g_api->joined()) return;
    next = Now() + 0.1;
    World& w = *g_world;
    std::set<int> moved = std::exchange(w.moved, {});
    for (auto& [id, g] : g_guests) {
        if (!g.ready || !w.shared) continue;
        if (!g.told) {  // everything so far
            g.told = true;
            std::string all;
            for (size_t e = w.scene->entities.size(); e < w.shapeOf.size(); ++e)
                if (w.shapeOf[e] >= 0) all += Fmt("m\t%d\t%d\n", int(e), w.game->Origin(int(e)));
            for (size_t e = 0; e < w.shapeOf.size(); ++e)
                if (const Shape* s = ShapeOf(int(e))) all += PoseLine(int(e), *s) + "\n";
            for (auto& [k, l] : w.playing) all += l + "\n";
            g_mail[id] = all + g_mail[id];
        } else
            for (int e : moved)
                if (const Shape* s = ShapeOf(e)) g_mail[id] += PoseLine(e, *s) + "\n";
    }
    for (auto it = g_mail.begin(); it != g_mail.end();) {
        std::string& t = it->second;
        if (!g_guests.count(it->first)) {
            it = g_mail.erase(it);
            continue;
        }
        const size_t cut = t.size() <= 7000 ? t.size() : t.rfind('\n', 7000) + 1;
        if (!cut || t.size() > 2000000) {
            it = g_mail.erase(it);
            continue;
        }
        g_api->call_native(g_self, "source-maps.mail", (std::to_string(it->first) + "\n" + t.substr(0, cut)).c_str());
        t.erase(0, cut);
        it = t.empty() ? g_mail.erase(it) : std::next(it);
    }
}

static std::wstring g_farTitle, g_farLine, g_farPrompt;

static void Read1(const std::string& line) {  // the joined player's side. nothing in here is to be trusted
    World& w = *g_world;
    const auto f = Split(line, '\t');
    const auto n = [&](size_t i) {
        const double v = i < f.size() ? atof(f[i].c_str()) : 0;
        return std::isfinite(v) ? std::clamp(v, -1e7, 1e7) : 0;
    };
    const auto v3 = [&](size_t i) { return Vec3{n(i), n(i + 1), n(i + 2)}; };
    const auto p3 = [&](size_t i) { return F3{float(n(i)), float(n(i + 1)), float(n(i + 2))}; };
    if (f[0].size() != 1) return;
    switch (f[0][0]) {
        case 'm':
            if (const int e = int(n(1)); e >= int(w.scene->entities.size()) && e < 20000) MakeCopy(e, int(n(2)));
            return;
        case 'p':
            if (Shape* s = ShapeOf(int(n(1))); s && f.size() > 8) {
                const Vec3 at = v3(2), &o = w.origin;
                const int flags = int(n(8));
                s->to = {o.x + at.x, o.y + at.y, o.z + at.z};
                s->toRot = v3(5);
                s->moving = true;
                Show(*s, s->pos, s->rot, flags & 1, flags & 2);
            }
            return;
        case 'b':
            Broke(int(n(1)), n(2) > 0, p3(3));
            return;
        case 's':
            if (f.size() > 8) PlayNamed(int(n(1)), f[8], {p3(5), float(n(2)), float(n(3))}, n(4) > 0);
            return;
        case 'q':
            g_mixer.Stop(int(n(1)));
            return;
        case 'e':
            PlayHit("boom", p3(1));
            return;
        case 'k':
            Quake(std::clamp(n(1), 0., 1.), std::clamp(n(2), 0., 20.));
            return;
        case 't':
            if (f.size() > 6) {
                std::string t = f[6];
                std::replace(t.begin(), t.end(), '\x1f', '\n');
                WriteText(f[1], t, float(n(2)), float(n(3)), kTextSize,
                          uint32_t(strtoul(f[4].c_str(), nullptr, 16)) & 0xffffff, float(n(5)));
            }
            return;
        case 'j':
            if (void* m = g_char ? At<void*>(g_char, off::CharacterMovement) : nullptr) {
                const Vec3 v = v3(1);
                auto& at = At<Vec3>(m, off::Velocity);
                at = {at.x + v.x, at.y + v.y, v.z > 0 ? v.z * 0.75 : at.z + v.z};
                if (v.z > 0 && At<uint8_t>(m, off::MovementMode) == 1) At<uint8_t>(m, off::MovementMode) = 3;
            }
            return;
        case 'v':
            g_pulls[g_char] = {v3(1), n(4) > 0};
            return;
        case 'h':
            if (f.size() > 3) {
                g_farTitle = Wide(f[1]);
                g_farLine = Wide(f[2]);
                g_farPrompt = Wide(f[3]);
            }
            return;
    }
}

static void Glide(double dt) {  // between what the host said
    for (auto& s : g_world->shapes) {
        if (!s.moving) continue;
        const double k = std::min(1.0, dt * 11);
        const auto turn = [&](double a, double b) { return a + std::remainder(b - a, 360) * k; };
        const double far1 = std::hypot(s.to.x - s.pos.x, s.to.y - s.pos.y, s.to.z - s.pos.z);
        const double left = std::max({std::abs(std::remainder(s.toRot.x - s.rot.x, 360)),
                                      std::abs(std::remainder(s.toRot.y - s.rot.y, 360)),
                                      std::abs(std::remainder(s.toRot.z - s.rot.z, 360))});
        if (far1 > 400 || (far1 < 0.1 && left < 0.1)) {
            s.moving = false;
            Show(s, s.to, s.toRot, s.shown, s.blocks);
            continue;
        }
        Show(s, {s.pos.x + (s.to.x - s.pos.x) * k, s.pos.y + (s.to.y - s.pos.y) * k, s.pos.z + (s.to.z - s.pos.z) * k},
             {turn(s.rot.x, s.toRot.x), turn(s.rot.y, s.toRot.y), turn(s.rot.z, s.toRot.z)}, s.shown, s.blocks);
    }
}

static double g_read;  // the number of the last piece

static void Unread() {
    std::map<double, std::string> got;
    for (int k = 0; k < 64; ++k)
        if (const char* t = g_api->shared(("source-maps.in." + std::to_string(k)).c_str()))
            if (const char* end = strchr(t, '\n'))
                if (const double n = atof(t); n > g_read) got[n] = end + 1;
    for (auto& [n, t] : got) {
        g_read = n;
        for (auto& l : Split(t, '\n'))
            if (!l.empty()) Read1(l);
    }
}
