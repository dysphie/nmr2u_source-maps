// the entities of a map: io, triggers, movers, items, npcs, objectives. knows nothing about the engine
#pragma once
#include <deque>
#include "nmo.h"

namespace src {
struct Player {
    F3 feet, eye, look;
    bool use = false, useHeld = false, attack = false;  // use, attack: since the last tick
    float reach = 100, damage = 25;
    int kind = 2;  // damage bits: 2 bullet, 4 slash, 128 club
    bool alive = true;
    unsigned keys = 0;  // key bits, for game_ui
};

enum Key { kForward = 1, kBack = 2, kLeft = 4, kRight = 8, kAttack = 16, kAttack2 = 32, kJump = 64 };

struct Act {
    enum What {
        Teleport,  // who, at, a = yaw, b = 1 keeps view and speed
        Hurt,      // who or ent, a = damage out of 100, b = damage bits
        Heal,      // who or ent, a
        Health,    // who or ent, a
        Fade,      // who, v = color 0..1, a = from, b = to, c = seconds, d = hold
        Shake,     // who, a = strength 0..1, b = seconds
        Text,      // who, text, name, at.x at.y = place 0..1 or -1, v = color, a = seconds. empty text removes
        Sound,     // ent, at, text = file, a = volume 0..1, b = radius, 0 everywhere
        Quiet,     // ent
        Explode,   // at, a = damage, b = radius
        Npc,       // ent wants a body, at, a = yaw, text = class
        Gone,      // ent: take its body away
        Strip,     // who
        Freeze,    // who, a
        Carry,     // who, a = 1 while they hold something
        FreezeNpcs,
        Infect,
        Camera,  // who, ent, a = 1 on
        Made,    // ent is a new copy and needs a mesh
        Restart,
        Loot,  // at, v = where its x points, w = its z, a = nailed down, b = how full an ammo box is 0..1, text = class
    } what;

    int who = -1, ent = -1;  // who: player number, -1 all
    F3 at{}, v{}, w{};
    float a = 0, b = 0, c = 0, d = 0;
    std::string text{}, name{};
};

class Game {
public:
    enum Kind : uint8_t {
        None,
        Door,
        Linear,
        Button,
        Wheel,
        Spin,
        Train,
        OldTrain,
        Timer,
        Touch,
        Hold,
        Npc,
        Maker,
        Area,
        Clock,
        Follow,
        Prop,
        Item,
        Waves
    };

    struct State {
        Kind kind = None;
        bool alive = true, on = true, locked = false, shown = true, solid = true, dirty = false, carried = false,
             ran = false, boxed = false, fresh = true, falling = false, wanted = false, born = false, full = false,
             empty = false, frozen = false, gone = false;
        int door = 0;  // 0 closed, 1 opening, 2 open, 3 closing
        int dir = 1, flags = 0, parent = -1, track = -1, user = -1, orig = -1, group = 0, maker = -1, count = 0,
            dead = 0, wave = 0;
        float open = 0, goal = 0, sign = 1, health = 0, value = 0, speed = 0, held = 0, angle = 0, harm = 0, yaw = 0,
              squash = 0;
        double next = 0, since = 0, calm = 0;
        F3 vel, lo, hi;
        Pose grip, local;
        std::vector<int> bag, in, hurt;
        std::vector<std::string> goods;
    };

    struct Body {
        Player p;
        std::string name;
        F3 push, shove;  // units a second, units
        float speed = 1, zone = 1, gravity = 1;
        bool god = false, noFall = false, frozen = false, out = false;
        int carrying = -1, aim = -1, ui = -1, box = -1;
        size_t had = 0;       // goods they were last shown
        double shut = -1;
        unsigned was = 0;
        double burn = 0, burnt = 0;
        float turn = 0;  // where they looked last, for what they carry
    };

    std::function<void(const std::string&)> say = [](auto&) {};
    std::function<void(const Act&)> act = [](auto&) {};
    std::function<void(int, bool)> hit = [](int, bool) {};                                 // entity, broken
    std::function<bool(int, const std::string&)> give = [](int, auto&) { return false; };  // player, class
    std::function<bool(int, const std::string&)> take = [](int, auto&) { return false; };  // same, out of a box
    std::function<bool(int, int)> box = [](int, int) { return false; };  // player, open box or -1. false: nothing to list
    std::function<float(F3, float)> floor = [](F3, float) { return -1.f; };                // free way down, -1 none
    std::function<float(F3, F3)> way = [](F3, F3) { return 1.f; };                         // how much of it is free, 0 to 1
    std::function<bool(int)> busy = [](int) { return false; };  // player, about to pick up something of the game
    std::function<bool(F3)> seen = [](F3) { return false; };
    std::function<bool(F3)> walk = [](F3) { return true; };  // whether zombies may stand there
    bool npcs = false;   // whether Act::Npc does anything
    bool items = false;  // whether Act::Loot does
    int mostNpcs = 120;
    std::map<std::string, std::string> words;  // lower-case keys
    std::deque<Entity> ents;                   // the scene's, then copies that templates made
    std::deque<State> st;
    std::vector<Body> bodies{1};
    double now = 0;

    Game(const Scene& s, std::optional<Nmo> nmo, uint32_t seed) : S(s), nmo_(std::move(nmo)), rng_(seed) {}

    static constexpr int kPlayer = -2;

    static int Who(int player) { return -2 - player; }

    static int Num(int who) { return -2 - who; }

    void Start() {
        for (size_t i = S.entities.size(); i < st.size(); ++i)
            if (st[i].kind == Npc && st[i].alive) act({Act::Gone, -1, int(i)});
        for (size_t i = 0; i < std::min(st.size(), S.entities.size()); ++i) {
            if (st[i].kind == Npc && st[i].alive) act({Act::Gone, -1, int(i)});
            if (ents[i].cls == "ambient_generic" && st[i].ran) act({Act::Quiet, -1, int(i)});
        }
        const size_t copies = st.size() > S.entities.size() ? st.size() - S.entities.size() : 0;
        if (!copies)
            ents.assign(S.entities.begin(), S.entities.end());
        else  // copies keep their place: somebody may hold a mesh for them
            std::copy(S.entities.begin(), S.entities.end(), ents.begin());
        st.assign(ents.size(), {});
        byName_.clear();
        byClass_.clear();
        queue_.clear();
        owed_.clear();
        hatch_ = 0;
        early_.clear();
        fired_.clear();
        route_.clear();
        for (size_t k = 0; k < bodies.size(); ++k)
            if (bodies[k].carrying >= 0) act({.what = Act::Carry, .who = int(k)});
        for (auto& b : bodies) b = {};
        current_ = nullptr;
        done_ = extracting_ = lost_ = waves_ = false;
        restartAt_ = leaveAt_ = 0;
        point_ = -1;
        step_ = end_ = groups_ = 0;
        now = 0;
        for (size_t i = 0; i < ents.size(); ++i) {
            st[i].orig = i < S.entities.size() ? int(i) : copyOf_[i - S.entities.size()];
            if (i >= S.entities.size()) {
                st[i].alive = false;
                st[i].dirty = true;
                continue;
            }
            Reset(int(i));
            Index(int(i));
        }
        for (size_t i = 0; i < S.entities.size(); ++i) st[i].grip = Spawned(int(i));
        for (size_t i = 0; i < S.entities.size(); ++i) Attach(int(i));
        Wanted();
        // what a template makes later isn't here yet
        for (size_t i = 0; i < S.entities.size(); ++i) {
            if (ents[i].cls == "point_template" && !(st[i].flags & 1))
                for (int t : Templated(int(i))) Hide(t);
            if (ents[i].cls.ends_with("template_maker"))
                Each(Low(ents[i].Get("templatename")), -1, -1, [&](int t) { Hide(t); });
        }
        Route();
        for (size_t i = 0; i < S.entities.size(); ++i) {
            st[i].dirty = true;
            if (st[i].alive) Spawn(int(i), true);
        }
        if (!route_.empty()) Begin(route_[0]);
    }

    void Pick(int player, const std::string& what) {  // empty closes
        if (size_t(player) >= bodies.size() || bodies[player].box < 0 || !bodies[player].p.alive) return;
        if (what.empty()) return Shut(player);
        Take(player, bodies[player].box, what);
    }

    void Tick(double dt, const Player& p) { Tick(dt, std::vector<Player>{p}); }

    void Tick(double dt, const std::vector<Player>& all) {
        dt = std::clamp(dt, 0.0, 0.1);
        now += dt;
        if (bodies.size() < all.size()) bodies.resize(all.size());
        for (size_t k = 0; k < bodies.size(); ++k) {
            Body& b = bodies[k];
            if (k < all.size())
                b.p = all[k];
            else
                b.p.alive = false;
            b.push = b.shove = {};
            b.zone = 1;
            b.noFall = false;
        }
        const auto began = std::chrono::steady_clock::now();
        for (int guard = 0; !queue_.empty() && queue_.begin()->first <= now && guard < 3000; ++guard) {
            if (guard % 64 == 63 && std::chrono::steady_clock::now() - began > std::chrono::milliseconds(50)) break;
            const Event e = queue_.begin()->second;
            queue_.erase(queue_.begin());
            caller_ = e.caller;
            Deliver(e);
        }
        loose_.clear();
        for (size_t i = 0; i < st.size(); ++i)
            if (const auto k = st[i].kind; st[i].alive && (k == Npc || k == Item || k == Prop))
                loose_.push_back(int(i));
        for (size_t i = 0; i < st.size(); ++i)
            if (st[i].alive && st[i].kind != None) Think(int(i), dt);
        for (int k : loose_) st[k].fresh = st[k].falling;
        Populate();
        Settle();
        for (size_t k = 0; k < bodies.size(); ++k) Hands(int(k), dt);
        Boxes();
        if (restartAt_ > 0 && now >= restartAt_) {
            restartAt_ = 0;
            act({Act::Restart});
        }
        if (leaveAt_ > 0) {
            const int left = std::max(0, int(leaveAt_ - now));
            Countdown("extract", left, "Extraction leaves in ");
            if (now >= leaveAt_) {
                leaveAt_ = 0;
                Expire();
            }
        }
        Settle();
    }

    Pose Where(int i, int depth = 0) const {
        if (i <= kPlayer) {
            const Body& b = bodies[std::min(size_t(Num(i)), bodies.size() - 1)];
            return {Axes({0, std::atan2(b.p.look.y, b.p.look.x) * 57.29578f, 0}), b.p.feet};
        }
        const State& s = st[i];
        const Pose own = s.grip * s.local;
        return s.parent == -1 || depth > 8 || s.carried ? own : Where(s.parent, depth + 1) * own;
    }

    // the player can break it, now or after more hits
    bool Breakable(int i) const {
        const Entity& e = ents[i];
        const State& s = st[i];
        if (e.part < 0 || !s.alive || !s.shown || s.carried) return false;
        if (e.cls.starts_with("func_breakable")) return true;
        return s.health > 0 && (e.cls.starts_with("func_physbox") || e.cls.starts_with("prop_"));
    }

    // doesn't break, but wants to know when it's hit
    bool Hittable(int i) const {
        const State& s = st[i];
        return ents[i].part >= 0 && s.alive && s.shown && !s.carried &&
               (s.kind == Button || Has(i, "ontakedamage") || Has(i, "ondamaged"));
    }

    // players walk through it, bullets don't
    static bool Debris(const Entity& e) {
        const int f = int(e.Num("spawnflags"));
        return (e.cls.starts_with("prop_physics") && (f & 4)) || (e.cls.starts_with("func_physbox") && (f & 0x4000));
    }

    bool Visible(int i) const { return st[i].alive && st[i].shown; }

    bool SolidNow(int i) const {
        const State& s = st[i];
        return s.alive && s.shown && s.solid && !s.carried && s.kind != Item && !(s.kind == Prop && Pickable(i));
    }

    // copies draw the same thing as this one
    int Origin(int i) const { return st[i].orig; }

    // what E would do: title|how|action, how being "" for no key, "E", or "H" and how far along in percent
    std::string Prompt(int player = 0) const {
        if (size_t(player) >= bodies.size()) return "";
        const Body& b = bodies[player];
        if (b.aim < 0 || size_t(b.aim) >= st.size()) return "";
        const std::string& c = ents[b.aim].cls;
        const State& s = st[b.aim];
        if (s.kind == Hold) {
            const int done = s.user == Who(player) ? std::clamp(int(100 * s.held / Length(b.aim)), 0, 100) : 0;
            return "|H" + std::to_string(done) + "|" + Job(b.aim);
        }
        if (c == "item_inventory_box") return "Supplies|E|Open";
        if (c == "nmrih_health_station") return "Health station|E|Heal";
        if (s.kind == Item || Pickable(b.aim)) return Label(b.aim) + "|E|Pick up";
        const std::string title = s.kind == Door ? "Door" : s.kind == Wheel ? "Wheel" : "";
        if (s.locked) return title + "||Locked";
        if (s.kind == Door) return title + "|E|" + (s.door == 0 || s.door == 3 ? "Open" : "Close");
        if (s.kind == Wheel) return title + "|H0|Turn";
        return title + "|E|Use";
    }

    // the tool stays home, holding E is enough
    std::string Job(int i) const {
        const Entity& e = ents[i];
        if (e.cls == "trigger_keypad") return "Enter code";
        if (e.cls != "trigger_progress_weapon") return "Use";
        const std::string tool = Low(e.Get("valid_weapon1")) + " " + Low(e.Get("valid_weapon2"));
        auto has = [&](const char* w) { return tool.find(w) != tool.npos; };
        if (has("extinguisher")) return "Extinguish";
        if (has("saw") || (has("welder") && Low(ObjectiveText()).find("cut") != std::string::npos)) return "Cut";
        return has("welder") ? "Weld" : "Use";
    }

    std::string ObjectiveText() const {
        if (lost_) return "Mission failed";
        if (done_) return "Extracted!";
        if (extracting_) return "Get to the extraction point";
        if (!current_) return "";
        const auto it = words.find(current_->text);
        return it != words.end() ? it->second : current_->name;
    }

    int StepNumber() const { return current_ ? step_ + 1 : 0; }

    int StepCount() const { return int(route_.size()); }

    bool Done() const { return done_; }

    bool Extracting() const { return extracting_; }

    std::optional<F3> Goal() const {
        std::optional<F3> best;
        float dist = 1e9f;
        auto offer = [&](int i) {
            if (!st[i].alive || st[i].carried) return;
            const F3 c = Middle(i);
            const float d = Len(c - bodies[0].p.feet);
            if (d < dist) dist = d, best = c;
        };
        if (extracting_) {
            for (size_t i = 0; i < st.size(); ++i)
                if (ents[i].cls == "func_nmrih_extractionzone" && st[i].on) offer(int(i));
            if (!best && point_ >= 0) offer(point_);
            return best;
        }
        if (!current_) return best;
        Each(current_->boundary, -1, -1, [&](int b) {
            for (int k = 1; k <= 10; ++k)
                if (const auto n = Low(ents[b].Get(("glowentity" + std::to_string(k) + "name").c_str())); !n.empty())
                    Each(n, b, -1, offer);
        });
        if (!best) Each(current_->boundary, -1, -1, offer);
        return best;
    }

    bool Complete() {  // !next
        if (extracting_) {
            Win();
            return true;
        }
        if (!current_) return false;
        Finish();
        return true;
    }

    std::optional<std::pair<F3, float>> Spawn() {
        std::vector<int> a;
        for (size_t i = 0; i < st.size(); ++i)
            if (ents[i].cls == "info_player_nmrih" && st[i].on && st[i].alive) a.push_back(int(i));
        if (a.empty())
            for (size_t i = 0; i < st.size(); ++i)
                if (ents[i].cls.starts_with("info_player") && st[i].alive) a.push_back(int(i));
        if (a.empty()) return {};
        const Pose p = Where(a[Random(int(a.size()))]);
        return std::pair{p.t, ToAngles(p).yaw};
    }

    void Input(const std::string& target, const std::string& input, const std::string& param = "") {
        Deliver({target, Low(input), param, kPlayer, -1});
    }

    void Moved(int i, F3 feet) {
        if (st[i].kind != Npc) return;
        st[i].grip.t = feet;
        st[i].local = {};
        st[i].parent = -1;
        st[i].boxed = false;
    }

    // a zombie that can't get on hits what is in front of it
    void Bash(F3 at, F3 dir) {
        const F3 to = at + Norm(dir) * 24;
        for (size_t k = 0; k < st.size(); ++k) {
            State& s = st[k];
            const bool door = s.kind == Door && s.alive && s.solid && s.door == 0;
            if (ents[k].part < 0 || (!door && !Breakable(int(k)))) continue;
            F3 lo, hi;
            Bounds(int(k), lo, hi);
            const F3 q{std::clamp(to.x, lo.x, hi.x), std::clamp(to.y, lo.y, hi.y), std::clamp(to.z, lo.z, hi.z)};
            if (Len(q - to) > 30) continue;
            if (Breakable(int(k)))
                Hurt(int(k), 25, -1, 128);
            else if (!s.locked && (ents[k].cls == "prop_door_rotating" || (s.flags & 256)) && Random(3) == 0)
                SetDoor(int(k), true, -1);
            return;
        }
    }

    bool Elsewhere(F3& at) {
        std::vector<int> areas;
        for (size_t k = 0; k < st.size(); ++k)
            if (st[k].kind == Area && st[k].on && st[k].alive) areas.push_back(int(k));
        return !areas.empty() && Spot(areas[Random(int(areas.size()))], at);
    }

    std::set<int> Copied() const {
        std::set<int> r;
        for (size_t i = 0; i < S.entities.size(); ++i)
            if (ents[i].cls == "point_template")
                for (int t : Templated(int(i))) r.insert(t);
        return r;
    }

    void Died(int i, int who = kPlayer) {
        if (st[i].kind != Npc || !st[i].alive) return;
        Fire(i, "ondeath", who);
        Remove(i);
    }

private:
    struct Event {
        std::string target, input, param;
        int activator, caller;
    };

    int Random(int n) { return n > 1 ? int(std::uniform_int_distribution<int>(0, n - 1)(rng_)) : 0; }

    float Random(float a, float b) { return a + (b - a) * Random(10001) / 10000.f; }

    static bool Match(const std::string& pat, const std::string& s) {
        return pat == s ||
               (!pat.empty() && pat.back() == '*' && s.compare(0, pat.size() - 1, pat, 0, pat.size() - 1) == 0);
    }

    void Index(int i) {
        if (!ents[i].name.empty()) byName_.emplace(ents[i].name, i);
        byClass_.emplace(ents[i].cls, i);
    }

    static void Forget(std::multimap<std::string, int>& m, const std::string& k, int i) {
        const auto [a, b] = m.equal_range(k);
        for (auto it = a; it != b; ++it)
            if (it->second == i) {
                m.erase(it);
                return;
            }
    }

    void Rename(int i, const std::string& n) {
        std::string& was = i <= kPlayer ? bodies[Num(i)].name : ents[i].name;
        if (!was.empty()) Forget(byName_, was, i);
        was = n;
        if (!n.empty()) byName_.emplace(n, i);
    }

    // a template without "keep names" gives each batch its own ones
    bool Knows(int i, int self) const {
        const int g = st[i].group;
        return !g || (self >= 0 && st[self].group == g);
    }

    bool Spent(int i) const {
        const Entity& e = ents[i];
        return !st[i].alive || e.cls == "trigger_once" || (st[i].kind == Button && e.Num("wait") < 0);
    }

    // everything a name means, players too
    std::vector<int> Find(const std::string& t, int self, int activator) const {
        std::vector<int> v;
        if (t.empty()) return v;
        if (t[0] == '!') {
            if (t == "!self" || t == "!caller") {
                if (self >= 0) v.push_back(self);
            } else if (t == "!activator") {
                if (activator != -1) v.push_back(activator);
            } else if (t == "!player" || t == "!pvsplayer")
                v.push_back(activator <= kPlayer ? activator : kPlayer);
            return v;
        }
        if (t == "player" || t == "player*")
            for (size_t k = 0; k < bodies.size(); ++k) v.push_back(Who(int(k)));
        const auto from = [&](const std::multimap<std::string, int>& m) {
            const std::string stem = t.back() == '*' ? t.substr(0, t.size() - 1) : t;
            for (auto it = m.lower_bound(stem); it != m.end() && Match(t, it->first); ++it)
                if (it->second < 0 || t.back() == '*' || Knows(it->second, self)) v.push_back(it->second);
        };
        from(byName_);
        if (v.empty()) from(byClass_);
        return v;
    }

    template <class F>
    void Each(const std::string& t, int self, int activator, F f) const {
        for (int i : Find(t, self, activator))
            if (i >= 0) f(i);
    }

    int First(const std::string& t, int self = -1, int activator = -1) const {
        for (int i : Find(t, self, activator))
            if (i >= 0 && st[i].alive) return i;
        return -1;
    }

    static std::array<std::string, 5> Split(const std::string& v) {
        std::array<std::string, 5> a;
        const char sep = v.find('\x1b') != v.npos ? '\x1b' : ',';
        size_t s = 0;
        for (int n = 0; n < 5; ++n) {
            const size_t e = n == 4 ? v.npos : v.find(sep, s);
            a[n] = v.substr(s, e == v.npos ? v.npos : e - s);
            if (e == v.npos) break;
            s = e + 1;
        }
        return a;
    }

    // target, input, parameter, delay, times
    void Fire(int i, const char* output, int activator, float extraDelay = 0, const std::string& value = "") {
        const auto& keys = ents[i].keys;
        for (size_t n = 0; n < keys.size(); ++n) {
            if (keys[n].first != output) continue;
            const auto a = Split(keys[n].second);
            if (a[0].empty() || a[1].empty()) continue;
            const int times = a[4].empty() ? -1 : atoi(a[4].c_str());
            if (times > 0) {
                int& used = fired_[{i, int(n)}];
                if (used >= times) continue;
                ++used;
            }
            float delay = 0;
            Numbers(a[3], &delay, 1);
            if (queue_.size() < 20000)
                queue_.emplace(now + std::max(0.f, delay) + extraDelay,
                               Event{Low(a[0]), Low(a[1]), a[2].empty() ? value : a[2], activator, i});
        }
    }

    static std::string Str(float v) {
        char b[32];
        snprintf(b, 32, "%g", v);
        return b;
    }

    bool Has(int i, const std::string& o) const {
        for (auto& [k, v] : ents[i].keys)
            if (k == o) return true;
        return false;
    }

    float Longest(int i, const char* output) const {
        float most = 0;
        for (auto& [k, v] : ents[i].keys)
            if (float d = 0; k == output && Numbers(Split(v)[3], &d, 1)) most = std::max(most, d);
        return most;
    }

    void Cancel(int caller) {
        std::erase_if(queue_, [&](auto& q) { return q.second.caller == caller; });
    }

    void Deliver(const Event& e) {
        if (current_ && e.input.starts_with("objectivecomplete") && e.target == current_->boundary &&
            First(e.target) < 0)
            return Finish();  // mapper forgot the boundary
        for (int i : Find(e.target, e.caller, e.activator))
            if (i <= kPlayer)
                Order(i, e.input, e.param, e.activator);
            else
                Input(i, e.input, e.param, e.activator);
    }

    void SetKey(int i, const std::string& k, const std::string& v) {
        for (auto& [a, b] : ents[i].keys)
            if (a == k) {
                b = v;
                return;
            }
        ents[i].keys.push_back({k, v});
    }

    static bool Is(const std::string& c, std::initializer_list<const char*> l) {
        for (auto* k : l)
            if (c == k) return true;
        return false;
    }

    static Kind KindOf(const Entity& e) {
        const std::string& c = e.cls;
        if (c.starts_with("func_door") || c == "prop_door_rotating") return Door;
        if (c == "func_movelinear" || c == "func_water_analog") return Linear;
        if (c == "func_button" || c == "func_rot_button") return Button;
        if (c == "momentary_rot_button") return Wheel;
        if (c == "func_rotating") return Spin;
        if (c == "func_tracktrain" || c == "func_tanktrain") return Train;
        if (c == "func_train") return OldTrain;
        if (c == "logic_timer") return Timer;
        if (Is(c, {"trigger_progress_use", "trigger_progress_weapon", "trigger_keypad"})) return Hold;
        if (c.starts_with("trigger_") || c == "func_nmrih_extractionzone") return Touch;
        if (c.starts_with("npc_") && c.ends_with("maker")) return Maker;
        if (c.starts_with("npc_")) return Npc;
        if (c == "func_zombie_spawn") return Area;
        if (c == "env_timer") return Clock;
        if (c == "logic_measure_movement") return Follow;
        if (c == "overlord_wave_controller") return Waves;
        if (c.starts_with("prop_physics") || c.starts_with("func_physbox") || c == "item_inventory_box") return Prop;
        for (auto* p : {"item_", "tool_", "fa_", "me_", "exp_", "bow_", "ammobox"})
            if (c.starts_with(p)) return Item;
        return None;
    }

    void Reset(int i) {
        const Entity& e = ents[i];
        const std::string& c = e.cls;
        const int orig = st[i].orig;
        State s;
        s.orig = orig;
        s.kind = KindOf(e);
        s.flags = int(e.Num("spawnflags"));
        s.health = e.health;
        s.value = e.Num(c == "math_counter" ? "startvalue" : "initialvalue");
        s.dirty = true;
        const int f = s.flags;
        s.on = !(e.Num("startdisabled") != 0 ||
                 ((s.kind == Hold || s.kind == Area || c == "info_player_nmrih" || c == "func_no_zombie_spawn") && (f & 1)));
        if (c == "func_brush") {
            const float solid = e.Num("solidity");
            if (!s.on) s.shown = false;
            s.solid = solid == 2 || (solid != 1 && s.on);
        }
        if (c.starts_with("prop_dynamic") && !s.on) s.shown = s.solid = false;
        if (c == "func_wall_toggle" && (f & 1)) s.shown = s.solid = s.on = false;
        if (c == "func_illusionary" || (s.kind == Spin && (f & 64)) || (c.starts_with("func_door") && (f & 8)) ||
            (c == "func_movelinear" && (f & 8)) || (s.kind == Train && (f & 8)) ||
            (c == "func_rot_button" && (f & 1)) || (s.kind == Wheel && (f & 1)) ||
            (c == "func_physbox" && e.Num("notsolid")))
            s.solid = false;
        s.locked = (s.kind == Door || s.kind == Button || s.kind == Wheel) && (f & 2048);
        s.speed = e.Num("speed");
        if (s.kind == Door || s.kind == Linear || s.kind == Wheel) s.speed = s.speed > 0 ? s.speed : 100;
        if (s.kind == Button && s.speed <= 0) s.speed = 40;
        if (s.kind == Train) {
            s.track = -2;
            s.value = e.Num("startspeed");  // startspeed is the top speed, yes
            if (s.value <= 0) s.value = s.speed > 0 ? s.speed : 100;
        }
        if (s.kind == OldTrain) {
            s.track = -2;
            s.value = s.speed > 0 ? s.speed : 100;
            s.speed = 0;
        }
        if (s.kind == Spin) {
            s.value = std::max(1.f, e.Num("maxspeed", 100));
            s.dir = f & 2 ? -1 : 1;
            s.speed = 0;
            s.goal = f & 1 ? 1.f : 0.f;
        }
        if (s.kind == Touch) s.harm = e.Num("damage", 10);
        if ((c == "prop_door_rotating" && (e.Num("spawnpos") > 0 || (f & 1))) ||
            (c.starts_with("func_door") && ((f & 1) || e.Num("spawnpos") == 1))) {
            s.door = 2;
            s.open = s.goal = 1;
            if (e.Num("spawnpos") == 2) s.sign = -1;
        }
        if (s.kind == Linear || s.kind == Wheel) s.open = s.goal = std::clamp(e.Num("startposition"), 0.f, 1.f);
        if (s.kind == Prop && ((f & 8) || (c.starts_with("func_physbox") && (f & 0x8000)))) s.frozen = true;
        if (c == "env_timer") s.held = e.Num("starttime", 60);
        if (c == "item_inventory_box" && !e.Num("spawnempty")) Stock(s, 8);
        if (c == "nmrih_safezone_supply") Stock(s, 4);
        st[i] = std::move(s);
    }

    Pose Spawned(int i) const {
        Pose p;
        p.t = ents[i].origin;
        // brush models are drawn where the map has them. movers keep the direction to move in "angles"
        if (!ents[i].brush) p.r = Axes(ents[i].angles);
        return p;
    }

    void Attach(int i) {
        std::string p = Low(ents[i].Get("parentname"));
        p = p.substr(0, p.find(','));
        if (p.empty()) return;
        for (int k : Find(p, i, -1))
            if (k != i && k >= 0) {
                SetParent(i, k);
                return;
            }
    }

    void SetParent(int i, int p) {
        for (int k = p, n = 0; k >= 0 && n < 20; k = st[k].parent, ++n)
            if (k == i) return;
        const Pose at = Where(i);
        State& s = st[i];
        s.parent = p;
        s.grip = (p == -1 ? at : Inverse(Where(p)) * at) * Inverse(s.local);
        Mark(i);
    }

    void Put(int i, const Pose& at) {
        State& s = st[i];
        s.grip = (s.parent == -1 ? at : Inverse(Where(s.parent)) * at) * Inverse(s.local);
        s.fresh = true;
        Mark(i);
    }

    void Mark(int i) {
        st[i].dirty = true;
        st[i].boxed = false;
    }

    // things some trigger or filter asks for: the player can carry them, whatever they are
    void Wanted() {
        std::vector<std::string> names, kinds;
        for (auto& e : ents) {
            if (e.cls == "filter_activator_name" && !Low(e.Get("filtername")).starts_with("!"))
                names.push_back(Low(e.Get("filtername")));
            if (e.cls.starts_with("phys_"))
                for (auto* k : {"attach1", "attach2"}) tied_.insert(Low(e.Get(k)));
            if (e.cls == "filter_activator_class") kinds.push_back(Low(e.Get("filterclass")));
        }
        for (size_t i = 0; i < st.size(); ++i) {
            if (st[i].kind != Prop && st[i].kind != Item) continue;
            for (auto& n : names)
                if (!n.empty() && !ents[i].name.empty() && Match(n, ents[i].name)) st[i].wanted = true;
            for (auto& n : kinds)
                if (!n.empty() && st[i].kind == Item && Match(n, ents[i].cls)) st[i].wanted = true;
        }
    }

    void Hide(int i) {
        st[i].alive = false;
        st[i].born = false;
        Mark(i);
    }

    void Remove(int i, bool family = true) {
        State& s = st[i];
        if (!s.alive) return;
        s.alive = false;
        Mark(i);
        for (auto& b : bodies) {
            if (b.carrying == i) {
                b.carrying = -1;
                act({.what = Act::Carry, .who = int(&b - bodies.data())});
            }
            if (b.aim == i) b.aim = -1;
            if (b.ui == i) b.ui = -1;
        }
        if (s.kind == Npc) {
            act({Act::Gone, -1, i});
            Lost(i);
        }
        if (ents[i].cls == "ambient_generic" && s.ran) act({Act::Quiet, -1, i});
        if (family)
            for (size_t k = 0; k < st.size(); ++k)
                if (st[k].parent == i && st[k].alive) Remove(int(k));
    }

    // early: the map is starting
    void Spawn(int i, bool early) {
        st[i].born = true;
        const std::string c = ents[i].cls;
        const State& s = st[i];
        if (items && Useless(i)) {
            Remove(i, false);
        } else if (items && s.kind == Item && Plain(i)) {
            Lay(i, c, 1);
            Remove(i, false);
        } else if (c == "random_spawner") {
            if (!(s.flags & 2)) {
                Roll(i);
                Remove(i, false);
            }
        } else if (c == "logic_auto") {
            for (auto* k : {"onmapspawn", "onnewgame", "onmultinewround", "onmultinewmap", "onmaptransition"})
                Fire(i, k, kPlayer);
            if (s.flags & 1) st[i].alive = false;
        } else if (c == "logic_relay")
            Fire(i, "onspawn", kPlayer);
        else if (s.kind == Timer)
            st[i].next = now + Wait(i);
        else if (c == "nmrih_game_state" && early)
            Fire(i, "onroundrestart", kPlayer);
        else if (c == "ambient_generic" && !(s.flags & 16))
            Noise(i, true);
        else if (s.kind == Npc)
            Ask(i);
        else if (c == "env_entity_maker" && (s.flags & 1))
            Input(i, "forcespawn", "", kPlayer);
        else if (c == "env_explosion" || c == "point_template")
            return;
        else if (s.kind == Maker)
            st[i].next = now + 0.1;
        else if (s.kind == Waves)
            st[i].next = now + 15;
    }

    std::vector<int> Templated(int t) const {
        std::vector<int> v;
        for (int k = 1; k <= 16; ++k) {
            char key[16];
            snprintf(key, 16, "template%02d", k);
            if (const auto n = Low(ents[t].Get(key)); !n.empty())
                Each(n, -1, -1, [&](int i) {
                    if (i != t && size_t(i) < S.entities.size() && !st[i].gone &&
                        std::find(v.begin(), v.end(), i) == v.end())
                        v.push_back(i);
                });
        }
        return v;
    }

    // a slot for another one of these. the original comes first, then what died, then a new copy
    int Slot(int orig, const std::vector<int>& taken) {
        const auto free = [&](int i) {
            return !st[i].alive && (!st[i].born || now > st[i].calm + 1) &&
                   std::find(taken.begin(), taken.end(), i) == taken.end();
        };
        if (free(orig)) return orig;
        for (size_t k = 0; k < copyOf_.size(); ++k)
            if (copyOf_[k] == orig && free(int(S.entities.size() + k))) return int(S.entities.size() + k);
        if (copyOf_.size() >= 1500) return -1;
        const int i = int(st.size());
        copyOf_.push_back(orig);
        ents.push_back(S.entities[orig]);
        st.push_back({});
        st[i].orig = orig;
        st[i].alive = false;
        if (ents[i].part >= 0) act({Act::Made, -1, i});
        return i;
    }

    // where: puts the template's spot there
    bool Make(int t, const Pose* where, int who) {
        const auto from = Templated(t);
        if (from.empty()) return false;
        std::vector<int> made;
        for (int o : from) {
            const int i = Slot(o, made);
            if (i < 0) return false;
            made.push_back(i);
        }
        bool own = false;  // names get their own number only if somebody in the batch uses them
        if (!(st[t].flags & 2))
            for (int o : from)
                for (auto& [k, v] : S.entities[o].keys)
                    if (k != "targetname" && k != "classname")
                        for (int n : from)
                            if (const auto& name = S.entities[n].name;
                                !name.empty() &&
                                (Low(v) == name || Low(v).starts_with(name + ",") || Low(v).starts_with(name + "\x1b")))
                                own = true;
        const int group = own ? ++groups_ : 0;
        const Pose move = where ? *where * Inverse(Spawned(t)) : Where(t) * Inverse(Spawned(t));
        for (size_t n = 0; n < made.size(); ++n) {
            const int i = made[n], o = from[n];
            Forget(byName_, ents[i].name, i);
            Forget(byClass_, ents[i].cls, i);
            std::string kept = ents[i].name;
            const bool wanted = st[o].wanted;
            fired_.erase(fired_.lower_bound({i, 0}), fired_.lower_bound({i + 1, 0}));
            ents[i] = S.entities[o];
            Reset(i);
            st[i].group = group;
            st[i].wanted = wanted;
            st[i].grip = move * Spawned(o);
            Index(i);
        }
        for (int i : made) Attach(i);
        for (int i : made) Spawn(i, false);
        if (who != -1) Fire(t, "onentityspawned", who);
        return true;
    }

    bool OnRoute(int id) const { return std::find(route_.begin(), route_.end(), id) != route_.end(); }

    void Route() {
        if (!nmo_ || nmo_->steps.empty()) return;
        std::set<int> linked;
        for (auto& x : nmo_->steps) linked.insert(x.next.begin(), x.next.end());
        std::vector<const Objective*> first;
        for (auto& x : nmo_->steps)
            if (!linked.count(x.id)) first.push_back(&x);
        const Objective* o = first.empty() ? &nmo_->steps[0] : first[Random(int(first.size()))];
        for (int guard = 0; o && guard < 200; ++guard) {
            route_.push_back(o->id);
            if (o->next.empty()) break;
            const int id = o->next[Random(int(o->next.size()))];
            if (nmo_->extractions.count(id)) {
                end_ = id;
                break;
            }
            o = nmo_->Find(id);
        }
        const auto drop = [&](const std::vector<std::string>& names) {
            for (auto& n : names) {
                const auto [x, y] = byName_.equal_range(n);
                for (auto it = x; it != y; ++it) {
                    Hide(it->second);
                    st[it->second].gone = true;
                }
            }
        };
        for (auto& x : nmo_->steps) drop(OnRoute(x.id) ? x.anti : x.ents);
    }

    void Begin(int id) {
        current_ = nmo_->Find(id);
        if (!current_) return;
        say("New objective: " + ObjectiveText());
        Each(current_->boundary, -1, -1, [&](int b) {
            Fire(b, "onobjectivebegin", b);
            if (early_.count(ents[b].name)) queue_.emplace(now + 1, Event{"!self", "objectivecomplete", "", b, b});
        });
    }

    void Finish(const std::string& zone = "") {
        if (!current_) return;
        const std::string b = current_->boundary;
        current_ = nullptr;
        if (zone.empty()) Each(b, -1, -1, [&](int i) { Fire(i, "onobjectiveend", i); });
        if (const int p = zone.empty() ? -1 : First(zone); p >= 0 && ents[p].cls == "nmrih_extract_point")
            Extract(p);
        else if (step_ + 1 < int(route_.size()))
            Begin(route_[++step_]);
        else
            Extract(nmo_ && nmo_->extractions.count(end_) ? First(nmo_->extractions.at(end_)) : -1);
    }

    void Extract(int point) {
        if (extracting_ || done_) return;
        extracting_ = true;
        current_ = nullptr;
        point_ = point;
        say("Get to the extraction point!");
        const std::string zone = point >= 0 ? Low(ents[point].Get("extractzone")) : "";
        bool any = false;
        if (!zone.empty())
            Each(zone, point, -1, [&](int i) {
                if (st[i].alive) st[i].on = st[i].fresh = any = true;
            });
        for (size_t i = 0; i < st.size() && !any; ++i)
            if (ents[i].cls == "func_nmrih_extractionzone") st[i].on = st[i].fresh = true;
        if (point >= 0) {
            Fire(point, "onextractionbegin", point);
            if (const float t = ents[point].Num("extracttime"); t > 0) leaveAt_ = now + t;
        }
    }

    void Win() {
        if (done_ || lost_) return;
        done_ = true;
        extracting_ = false;
        leaveAt_ = 0;
        act({.what = Act::Text, .name = "extract"});
        say("You reached extraction.");
        for (size_t i = 0; i < st.size(); ++i)
            if (ents[i].cls == "nmrih_extract_point" && (point_ < 0 || point_ == int(i))) {
                Fire(int(i), "onallplayersextracted", int(i));
                Fire(int(i), "onextractionend", int(i));
            }
    }

    void Expire() {
        if (done_ || lost_) return;
        if (point_ >= 0) Fire(point_, "onextractionexpired", point_);
        if (point_ >= 0) Fire(point_, "onextractionend", point_);
        Fail("Extraction left without you.");
    }

    void Fail(const std::string& why) {
        if (done_ || lost_) return;
        lost_ = true;
        extracting_ = false;
        current_ = nullptr;
        leaveAt_ = 0;
        act({.what = Act::Text, .name = "extract"});
        say(why);
        if (restartAt_ <= 0) restartAt_ = now + 8;
    }

    std::string Words(const std::string& t) const {
        if (t.empty()) return t;
        const auto it = words.find(Low(t[0] == '#' ? t.substr(1) : t));
        std::string s = it != words.end() ? it->second : t;
        for (size_t p; (p = s.find("\\n")) != s.npos;) s.replace(p, 2, "\n");
        return s;
    }

    void Countdown(const std::string& name, int left, const std::string& before) {
        if (left == shownLeft_) return;
        shownLeft_ = left;
        char b[16];
        snprintf(b, 16, "%d:%02d", left / 60, left % 60);
        act({.what = Act::Text, .at = {0.5f, 0.1f, 0}, .v = {1, 1, 1}, .a = 3, .text = before + b, .name = name});
    }

    std::string Label(int i) const {
        std::string n = ents[i].cls;
        if (n.starts_with("prop_") || n.starts_with("func_")) {
            n = ents[i].brush ? ents[i].name : Low(ents[i].Get("model"));
            n = n.substr(n.rfind('/') + 1);
            n = n.substr(0, n.find('.'));
        } else
            n = n.substr(n.find('_') + 1);
        std::replace(n.begin(), n.end(), '_', ' ');
        return n;
    }

    // nmrih2 has no such thing, and the jobs for it work with empty hands
    bool Useless(int i) const {
        return !st[i].wanted && !Has(i, "onplayerpickup") && !Has(i, "onpickup") &&
               Is(ents[i].cls, {"tool_welder", "tool_extinguisher", "tool_flare_gun", "item_walkietalkie", "ammobox_flare",
                                "ammobox_fuel"});
    }

    // nothing in the map cares about it, so any item of that kind does
    bool Plain(int i) const {
        if (st[i].wanted || !ents[i].name.empty() || st[i].parent != -1) return false;
        for (auto& [k, v] : ents[i].keys)
            if (k.starts_with("on") && v.find_first_of(",\x1b") != v.npos) return false;
        return true;
    }

    void Lay(int i, const std::string& cls, float full) {
        const Pose w = Where(i);
        act({.what = Act::Loot,
             .ent = i,
             .at = w.t,
             .v = w.r[0],
             .w = w.r[2],
             .a = float(st[i].flags & 1),
             .b = full,
             .text = cls});
    }

    // random_spawner: keys are chances out of 100, or shares if they add up to more
    void Roll(int i) {
        if (!items) return;
        static const std::map<std::string, std::vector<int>> kinds{
            {"any", {0, 1, 2, 3, 4}}, {"firearm", {0}},  {"handgun", {5}}, {"shotgun", {6}}, {"rifle", {7}},
            {"machinegun", {8}},      {"military", {8}}, {"melee", {1}},   {"item", {2}},    {"ammo", {3}},
            {"explosive", {4}}};
        std::vector<std::pair<std::string, float>> w;
        float all = 0;
        for (auto& [k, v] : ents[i].keys) {
            bool known = kinds.count(k) > 0;
            for (auto* p : {"fa_", "me_", "exp_", "tool_", "item_", "bow_", "ammobox_"}) known |= k.starts_with(p);
            float x = 0;
            if (!known || !Numbers(v, &x, 1) || x <= 0) continue;
            w.push_back({k, x});
            all += x;
        }
        float at = Random(0, std::max(100.f, all));
        for (auto& [k, x] : w)
            if ((at -= x) < 0) {
                std::string cls = k;
                if (const auto it = kinds.find(k); it != kinds.end()) {
                    const auto& p = Pool(it->second[Random(int(it->second.size()))]);
                    cls = p[Random(int(p.size()))];
                }
                const float lo = ents[i].Num("ammo_fill_pct_min", 100), hi = ents[i].Num("ammo_fill_pct_max", 100);
                Lay(i, cls, std::clamp(Random(std::min(lo, hi), std::max(lo, hi)) / 100, 0.05f, 1.f));
                Fire(i, "onitemspawn", i);
                return;
            }
    }

    static const std::vector<const char*>& Pool(int kind) {
        static const std::vector<const char*> p[] = {
            {"fa_1911",    "fa_m92fs", "fa_glock17", "fa_mkiii",  "fa_sw686",          "fa_870",        "fa_500a",
             "fa_superx3", "fa_sv10",  "fa_1022",    "fa_sks",    "fa_cz858",          "fa_m16a4",      "fa_fnfal",
             "fa_mp5a3",   "fa_mac10", "fa_sako85",  "fa_jae700", "fa_winchester1892", "bow_deerhunter"},
            {"me_bat_metal", "me_crowbar", "me_hatchet", "me_axe_fire", "me_machete", "me_sledge", "me_shovel",
             "me_pickaxe", "me_wrench", "me_pipe_lead", "me_kitknife", "me_cleaver", "me_etool", "me_fubar",
             "me_chainsaw", "me_abrasivesaw"},
            {"item_bandages", "item_first_aid", "item_pills", "item_gene_therapy", "item_maglite", "item_walkietalkie"},
            {"ammobox_9mm", "ammobox_45acp", "ammobox_357", "ammobox_12gauge", "ammobox_22lr", "ammobox_308",
             "ammobox_556", "ammobox_762mm", "ammobox_arrow", "ammobox_board"},
            {"exp_molotov", "exp_grenade", "exp_tnt"},
            {"fa_1911", "fa_m92fs", "fa_glock17", "fa_mkiii", "fa_sw686"},
            {"fa_870", "fa_500a", "fa_superx3", "fa_sv10"},
            {"fa_1022", "fa_sks", "fa_sako85", "fa_jae700", "fa_winchester1892", "fa_fnfal"},
            {"fa_cz858", "fa_m16a4", "fa_fnfal", "fa_mp5a3", "fa_mac10"}};
        return p[kind];
    }

    void Stock(State& s, int n) {
        static const int mix[] = {0, 3, 2, 3, 1, 3, 4, 2};
        for (int k = 0; k < n; ++k) {
            const auto& p = Pool(mix[k % 8]);
            s.goods.push_back(p[Random(int(p.size()))]);
        }
    }

    void Bounds(int i, F3& lo, F3& hi) const {
        const State& s = st[i];
        const bool keep = s.parent == -1 && !s.carried;
        if (keep && s.boxed) {
            lo = s.lo;
            hi = s.hi;
            return;
        }
        const Part& p = S.parts[ents[i].part];
        const Pose w = Where(i);
        lo = {1e9f, 1e9f, 1e9f};
        hi = lo * -1;
        for (int k = 0; k < 8; ++k) {
            const F3 c = w * F3{k & 1 ? p.hi.x : p.lo.x, k & 2 ? p.hi.y : p.lo.y, k & 4 ? p.hi.z : p.lo.z};
            lo = {std::min(lo.x, c.x), std::min(lo.y, c.y), std::min(lo.z, c.z)};
            hi = {std::max(hi.x, c.x), std::max(hi.y, c.y), std::max(hi.z, c.z)};
        }
        if (keep) {
            State& m = const_cast<State&>(s);
            m.lo = lo;
            m.hi = hi;
            m.boxed = true;
        }
    }

    // does the box reach into the thing by more than `deep`
    bool Inside(int i, F3 lo, F3 hi, float deep = 0) const {
        if (ents[i].part < 0) return false;
        const Part& p = S.parts[ents[i].part];
        if (p.lo.x > p.hi.x) return false;
        F3 a, b;
        Bounds(i, a, b);
        if (a.x > hi.x - deep || b.x < lo.x + deep || a.y > hi.y - deep || b.y < lo.y + deep || a.z > hi.z - deep ||
            b.z < lo.z + deep)
            return false;
        if (p.hulls.empty()) return true;
        const Pose w = Where(i);
        const F3 mid = Inverse(w) * ((lo + hi) * 0.5f), half = (hi - lo) * 0.5f;
        for (auto& h : p.hulls) {
            bool in = true;
            for (auto& q : h) {
                const F3 n = Turn(w.r, q.n);
                if (Dot(q.n, mid) - q.d >
                    std::abs(n.x) * half.x + std::abs(n.y) * half.y + std::abs(n.z) * half.z - deep) {
                    in = false;
                    break;
                }
            }
            if (in) return true;
        }
        return false;
    }

    F3 Middle(int i) const {
        if (ents[i].part < 0 || S.parts[ents[i].part].lo.x > S.parts[ents[i].part].hi.x) return Where(i).t;
        F3 a, b;
        Bounds(i, a, b);
        return (a + b) * 0.5f;
    }

    float Size(int i) const {
        const Part& p = S.parts[ents[i].part];
        return Len(p.hi - p.lo);
    }

    static F3 Low3(const Body& b) { return b.p.feet - F3{14, 14, 0}; }

    static F3 High3(const Body& b) { return b.p.feet + F3{14, 14, 70}; }

    bool Dir(int i, const char* key, F3& dir) const {
        float a[3]{};
        if (!Numbers(ents[i].Get(key), a, 3) && !Numbers(ents[i].Get("angles"), a, 3)) return false;
        dir = a[0] == 0 && a[1] == -1 && a[2] == 0   ? F3{0, 0, 1}  // old maps: up and down
              : a[0] == 0 && a[1] == -2 && a[2] == 0 ? F3{0, 0, -1}
                                                     : Axes({a[0], a[1], a[2]})[0];
        return true;
    }

    static Angles3 Around(int f, float a, int roll, int pitch) {
        return f & roll ? Angles3{0, 0, a} : f & pitch ? Angles3{a, 0, 0} : Angles3{0, a, 0};
    }

    void Think(int i, double dt) {
        State& s = st[i];
        const Entity& e = ents[i];
        switch (s.kind) {
            case Door:
            case Button:
                Swing(i, dt);
                break;
            case Linear:
                Slide(i, dt);
                break;
            case Wheel:
                TurnWheel(i, dt);
                break;
            case Spin:
                Rotate(i, dt);
                break;
            case Train:
                Drive(i, dt);
                break;
            case OldTrain:
                Ride(i, dt);
                break;
            case Timer:
                if (s.on && now >= s.next) {
                    s.next = now + Wait(i);
                    if (s.flags & 1) {
                        s.ran = !s.ran;
                        Fire(i, s.ran ? "ontimerhigh" : "ontimerlow", i);
                    } else
                        Fire(i, "ontimer", i);
                }
                break;
            case Touch:
                Trigger(i);
                break;
            case Prop:
                if (!Bump(i, dt) && s.falling) Fall(i, dt);
                break;
            case Item:
                if (s.falling) Fall(i, dt);
                break;
            case Maker:
                if (s.on && now >= s.next) {
                    s.next = now + std::max(0.1f, e.Num("spawnfrequency", 5));
                    Hatch(i, false);
                }
                break;
            case Area:
                Fill(i);
                break;
            case Waves:
                Wave(i);
                break;
            case Clock:
                if (s.ran) {
                    s.held = std::max(0.f, s.held - float(dt));
                    if (s.shown && s.on) Countdown("timer", int(std::ceil(s.held)), "");
                    if (s.held <= 0) {
                        s.ran = false;
                        Fire(i, "ontimerfinished", i);
                    }
                }
                break;
            case Follow:
                if (s.on) Mirror(i);
                break;
            case Npc:
                if (!npcs && s.next > 0 && now >= s.next) Died(i);
                break;
            default:
                break;
        }
    }

    void Settle() {
        for (int depth = 0; depth < 8; ++depth) {
            bool more = false;
            for (State& c : st)
                if (!c.dirty && c.alive &&
                    (c.parent >= 0 ? st[c.parent].dirty : c.parent <= kPlayer && c.kind != Npc)) {
                    c.dirty = more = true;
                    c.boxed = false;
                }
            if (!more) break;
        }
    }

    // crush: what happens when they don't fit
    void Shove(int i, const Pose& was, double dt, float harm) {
        State& s = st[i];
        if (!s.solid || !s.shown || ents[i].part < 0) return;
        const Pose at = Where(i);
        bool stuck = false;
        for (size_t k = 0; k < bodies.size(); ++k) {
            Body& b = bodies[k];
            if (!b.p.alive || !Inside(i, Low3(b), High3(b), 2)) continue;
            const F3 by = at * (Inverse(was) * b.p.feet) - b.p.feet;
            b.shove = b.shove + by;
            stuck = true;
            if (s.squash > 0.4f) {
                if (harm > 0) act({.what = Act::Hurt, .who = int(k), .ent = i, .a = harm, .b = 1});
                if (s.kind == Door) {
                    const bool up = s.door == 1;
                    Fire(i, up ? "onblockedopening" : "onblockedclosing", Who(int(k)));
                    if (!ents[i].Num("forceclosed") && ents[i].Num("wait", -1) >= 0) s.door = up ? 3 : 1;
                }
                s.squash = 0;
            }
        }
        s.squash = stuck ? s.squash + float(dt) : 0;
    }

    float Travel(int i, F3& dir) const {
        const Entity& e = ents[i];
        const State& s = st[i];
        dir = {};
        if (e.cls == "func_door" || e.cls == "func_button") {
            if (s.kind == Button && (s.flags & 1)) return 0;
            if (!Dir(i, "movedir", dir) || e.part < 0) return 0;
            const Part& p = S.parts[e.part];
            const F3 z = p.hi - p.lo - F3{2, 2, 2};
            const float lip = e.Num("lip");
            return std::abs(dir.x * z.x) + std::abs(dir.y * z.y) + std::abs(dir.z * z.z) -
                   (s.kind == Button && lip == 0 ? 4 : lip);
        }
        return e.Num("distance", 90);
    }

    void SetDoor(int i, bool open, int who, bool chain = true) {
        State& s = st[i];
        const Entity& e = ents[i];
        if (open == (s.door == 1 || s.door == 2)) return;
        if (open) {
            const Pose w = Where(i);
            const Body* b = who <= kPlayer ? &bodies[Num(who)] : &bodies[0];
            s.sign = 1;
            if (e.cls == "prop_door_rotating") {
                const float od = e.Num("opendir");
                s.sign = od == 1 ? 1.f : od == 2 ? -1.f : Dot(b->p.feet - w.t, w.r[0]) > 0 ? 1.f : -1.f;
            } else if (e.cls == "func_door_rotating") {
                if (!(s.flags & (16 | 64 | 128)) && who <= kPlayer) {
                    const F3 d = b->p.feet - w.t, n = d + Norm({b->p.look.x, b->p.look.y, 0}) * 10;
                    if (d.x * n.y - d.y * n.x < 0) s.sign = -1;
                }
                if (s.flags & 2) s.sign = -s.sign;
            }
        }
        s.door = open ? 1 : 3;
        s.user = who;
        s.squash = 0;
        Fire(i, open ? "onopen" : "onclose", who);
        if (!(s.flags & 4096)) Creak(i, open ? "noise1" : "startclosesound", "noise1");
        if (!chain) return;
        for (auto* k : {"slavename", "chainstodoor"})
            if (const auto t = Low(e.Get(k)); !t.empty())
                Each(t, i, -1, [&](int n) {
                    if (n != i && st[n].kind == Door && st[n].alive) SetDoor(n, open, who, false);
                });
    }

    void Swing(int i, double dt) {
        State& s = st[i];
        const Entity& e = ents[i];
        const bool door = s.kind == Door;
        if (s.door == 2 && s.next > 0 && now >= s.next) {
            s.next = 0;
            if (door)
                SetDoor(i, false, s.user);
            else
                s.door = 3;
        }
        if (s.door != 1 && s.door != 3 && !s.fresh) return;
        F3 dir;
        const float travel = Travel(i, dir);
        const Pose was = Where(i);
        if (s.door == 1 || s.door == 3) {
            const float step = std::abs(travel) < 0.5f ? 1 : float(dt) * std::max(1.f, s.speed) / std::abs(travel);
            s.open = std::clamp(s.open + (s.door == 1 ? step : -step), 0.f, 1.f);
        }
        s.fresh = false;
        s.local = {};
        if (e.cls == "func_door" || e.cls == "func_button")
            s.local.t = dir * (travel * s.open);
        else
            s.local.r = Axes(Around(e.cls == "prop_door_rotating" ? 0 : s.flags,
                                    travel * s.open * s.sign * (!door && (s.flags & 2) ? -1 : 1), 64, 128));
        Mark(i);
        Shove(i, was, dt, door ? e.Num("dmg") : 0);
        if (s.door == 1 && s.open >= 1) {
            s.door = 2;
            const float w = e.Num(e.cls == "prop_door_rotating" ? "returndelay" : "wait", door ? -1.f : 1.f);
            s.next = w < 0 || (s.flags & 32) ? 0 : now + (door ? w : std::max(0.01f, w == 0 ? 1 : w));
            Fire(i, door ? "onfullyopen" : "onin", s.user);
            if (door && !(s.flags & 4096)) Creak(i, "noise2", "closesound");
        } else if (s.door == 3 && s.open <= 0) {
            s.door = 0;
            Fire(i, door ? "onfullyclosed" : "onout", s.user);
            if (door && !(s.flags & 4096)) Creak(i, "closesound", "noise2");
        }
    }

    void Press(int i, int who, bool back = false) {
        State& s = st[i];
        if (s.locked) {
            Fire(i, "onuselocked", who);
            return;
        }
        if (s.door == 1 || s.door == 3) return;
        if (s.door == 2 && !(s.flags & 32) && !back) return;
        s.user = who;
        Fire(i, "onpressed", who);
        if (const int n = int(ents[i].Num("sounds")); n > 0)
            act({.what = Act::Sound,
                 .ent = i,
                 .at = Middle(i),
                 .a = 1,
                 .b = 800,
                 .text = "buttons/button" + std::to_string(n) + ".wav"});
        s.door = s.door == 2 ? 3 : 1;
    }

    void Creak(int i, const char* key, const char* other) {
        std::string f = SoundName(ents[i].Get(key));
        if (f.empty()) f = SoundName(ents[i].Get(other));
        if (!f.empty() && ents[i].part >= 0)
            act({.what = Act::Sound, .ent = i, .at = Middle(i), .a = 1, .b = 1200, .text = f});
    }

    void Slide(int i, double dt) {  // func_movelinear
        State& s = st[i];
        if (s.open == s.goal && !s.fresh) return;
        F3 dir{0, 0, 1};
        Dir(i, "movedir", dir);
        const float travel = ents[i].Num("movedistance", 100), start = ents[i].Num("startposition");
        const Pose was = Where(i);
        const float step = float(dt) * std::max(0.1f, s.speed) / std::max(0.1f, std::abs(travel));
        const bool moved = s.open != s.goal;
        s.open = s.open < s.goal ? std::min(s.goal, s.open + step) : std::max(s.goal, s.open - step);
        s.fresh = false;
        s.local.t = dir * (travel * (s.open - std::clamp(start, 0.f, 1.f)));
        Mark(i);
        Shove(i, was, dt, ents[i].Num("blockdamage"));
        if (moved && s.open == s.goal) {
            if (s.open >= 1) Fire(i, "onfullyopen", i);
            if (s.open <= 0) Fire(i, "onfullyclosed", i);
            Creak(i, "stopsound", "stopsound");
        }
    }

    void Glide(int i, float to) {
        State& s = st[i];
        to = std::clamp(to, 0.f, 1.f);
        if (s.goal == s.open && to != s.open) Creak(i, "startsound", "startsound");
        s.goal = to;
    }

    void TurnWheel(int i, double dt) {
        State& s = st[i];
        const Entity& e = ents[i];
        const float range = std::max(1.f, std::abs(e.Num("distance", 90)));
        const float back = e.Num("returnspeed");
        const Pose was = Where(i);
        const float before = s.open;
        if (s.user != -1 && now - s.since > 0.15) {  // let go
            Fire(i, "onunpressed", s.user);
            s.user = -1;
            s.goal = s.open;
            if (!(s.flags & 32) && back > 0) s.goal = 0;
        }
        if (s.user != -1)
            s.open = std::clamp(s.open + s.dir * float(dt) * s.speed / range, 0.f, 1.f);
        else if (s.open != s.goal) {
            const float step = float(dt) * (s.ran ? s.speed : back > 0 ? back : s.speed) / range;
            s.open = s.open < s.goal ? std::min(s.goal, s.open + step) : std::max(s.goal, s.open - step);
            if (s.open == s.goal) {
                s.ran = false;
                Fire(i, "onreachedposition", i);
            }
        }
        if (s.open == before && !s.fresh) return;
        s.fresh = false;
        s.local.r = Axes(Around(s.flags,
                                (s.open - std::clamp(e.Num("startposition"), 0.f, 1.f)) * range *
                                    (e.Num("distance") < 0 ? -1 : 1) * (s.flags & 2 ? -1 : 1),
                                64, 128));
        Mark(i);
        Shove(i, was, dt, 0);
        if (s.open == before) return;
        if (!s.frozen) Fire(i, "position", s.user != -1 ? s.user : i, 0, Str(s.open));
        if (s.open >= 1) Fire(i, "onfullyclosed", s.user);  // the game has these two the other way round
        if (s.open <= 0) Fire(i, "onfullyopen", s.user);
    }

    void Rotate(int i, double dt) {
        State& s = st[i];
        if (s.speed == s.goal && s.goal == 0) return;
        const Entity& e = ents[i];
        const float rate = s.flags & 16 ? float(dt) * std::clamp(e.Num("fanfriction", 20) / 100, 0.05f, 1.f) : 10.f;
        s.speed = s.speed < s.goal ? std::min(s.goal, s.speed + rate) : std::max(s.goal, s.speed - rate);
        const Pose was = Where(i);
        s.angle = std::fmod(s.angle + s.dir * s.speed * s.value * float(dt), 360.f);
        s.local.r = Axes(Around(s.flags, s.angle, 4, 8));
        Mark(i);
        Shove(i, was, dt, s.flags & 32 || e.Num("dmg") > 0 ? std::max(1.f, e.Num("dmg")) : 0);
    }

    int Ahead(int track, bool back) const {
        if (track < 0) return -1;
        if (!back) {
            const State& s = st[track];
            if (s.ran && !(s.flags & 4))
                if (const int a = First(Low(ents[track].Get("altpath")), track); a >= 0) return a;
            return First(Low(ents[track].Get("target")), track);
        }
        const State& s = st[track];
        if (s.ran && (s.flags & 4))
            if (const int a = First(Low(ents[track].Get("altpath")), track); a >= 0) return a;
        const std::string& me = ents[track].name;
        if (me.empty()) return -1;
        for (size_t i = 0; i < st.size(); ++i)
            if (st[i].alive && ents[i].cls == "path_track" &&
                (Low(ents[i].Get("target")) == me || (st[i].ran && Low(ents[i].Get("altpath")) == me)))
                return int(i);
        return -1;
    }

    bool Closed(int track) const { return !st[track].on || (st[track].flags & 1); }

    void Arrive(int train, int track) {
        State& s = st[train];
        s.track = track;
        s.calm = -1;  // the way ahead is looked up again
        Fire(track, "onpass", train);
        if (const float v = ents[track].Num("speed"); v > 0 && s.speed > 0) s.speed = v;
        if (st[track].flags & 2) st[track].flags |= 1;
    }

    F3 Rail(int train, int track) const { return Where(track).t + F3{0, 0, ents[train].Num("height", 4)}; }

    void Drive(int i, double dt) {
        State& s = st[i];
        const Entity& e = ents[i];
        if (s.track == -2) {
            s.track = First(Low(e.Get("target")), i);
            if (s.track < 0) return;
            Pose p = Where(i);
            p.t = Rail(i, s.track);
            Steer(i, p, true);
            Put(i, p);
            Arrive(i, s.track);
            if (s.speed > 0) Fire(i, "onstart", i);
        }
        if (s.speed <= 0 || s.track < 0) return;
        const Pose was = Where(i);
        Pose p = was;
        float left = s.speed * float(dt);
        for (int guard = 0; left > 0 && guard < 20; ++guard) {
            if (s.calm < 0) {
                s.count = Ahead(s.track, s.dir < 0);
                s.calm = 0;
            }
            const int next = s.count;
            if (next < 0 || !st[next].alive || Closed(next)) {
                s.speed = 0;  // dead end
                s.calm = -1;
                break;
            }
            const F3 to = Rail(i, next), d = to - p.t;
            const float len = Len(d);
            if (st[next].flags & 16) {  // jumps there
                p.t = to;
                Arrive(i, next);
                continue;
            }
            if (len > left) {
                p.t = p.t + d * (left / len);
                left = 0;
            } else {
                p.t = to;
                left -= len;
                Arrive(i, next);
                Fire(i, "onnextpoint", i);
                if (s.speed <= 0) break;
            }
        }
        Steer(i, p, false);
        Put(i, p);
        Shove(i, was, dt, e.Num("dmg"));
    }

    // points the train along the way, seen from a wheelbase ahead
    void Steer(int i, Pose& p, bool now1) {
        const Entity& e = ents[i];
        State& s = st[i];
        if ((s.flags & 16) || e.Num("orientationtype", 1) == 0) return;
        float left = std::max(8.f, e.Num("wheels", 50));
        F3 at = p.t;
        int t = s.track;
        for (int guard = 0; left > 0 && guard < 12; ++guard) {
            const int n = Ahead(t, false);
            if (n < 0 || n == t) break;
            const F3 d = Rail(i, n) - at;
            const float len = Len(d);
            if (len > left) {
                at = at + d * (left / len);
                break;
            }
            at = Rail(i, n);
            left -= len;
            t = n;
        }
        const F3 d = at - p.t;
        if (std::hypot(d.x, d.y) < 1) return;
        const float yaw = std::atan2(d.y, d.x) * 57.29578f,
                    pitch = s.flags & 1 ? 0 : -std::atan2(d.z, std::hypot(d.x, d.y)) * 57.29578f;
        (void)now1;
        p.r = Axes({pitch, yaw, 0});
    }

    void Ride(int i, double dt) {  // func_train
        State& s = st[i];
        const Part* q = ents[i].part >= 0 ? &S.parts[ents[i].part] : nullptr;
        const F3 mid = q ? (q->lo + q->hi) * 0.5f : F3{};
        if (s.track == -2) {
            s.track = First(Low(ents[i].Get("target")), i);
            if (s.track < 0) return;
            Pose p = Where(i);
            p.t = Where(s.track).t - mid;
            Put(i, p);
            if (ents[i].name.empty()) s.speed = s.value;
            s.count = First(Low(ents[s.track].Get("target")), s.track);
        }
        if (s.speed <= 0 || s.count < 0 || now < s.next) return;
        const Pose was = Where(i);
        Pose p = was;
        const F3 to = Where(s.count).t - mid, d = to - p.t;
        const float len = Len(d), left = s.speed * float(dt);
        if (len > left)
            p.t = p.t + d * (left / len);
        else {
            p.t = to;
            const int c = s.track = s.count;
            Fire(c, "onpass", i);
            if (const float v = ents[c].Num("speed"); v > 0) s.value = s.speed = v;
            const float w = ents[c].Num("wait");
            if (w > 0) s.next = now + w;
            if (w < 0 || (st[c].flags & 1)) s.speed = 0;
            s.count = First(Low(ents[c].Get("target")), c);
        }
        Put(i, p);
        Shove(i, was, dt, ents[i].Num("dmg"));
    }

    // logic_measure_movement: one thing copies how another moves
    void Mirror(int i) {
        const auto& e = ents[i];
        const auto from = Find(Low(e.Get("measuretarget")), i, -1);
        const int base = First(Low(e.Get("measurereference")), i), to = First(Low(e.Get("target")), i),
                  goal = First(Low(e.Get("targetreference")), i);
        if (from.empty() || base < 0 || to < 0 || goal < 0) return;
        Pose p = Where(from[0]);
        if (from[0] <= kPlayer && e.Num("measuretype") == 1) {
            const Body& b = bodies[std::min(size_t(Num(from[0])), bodies.size() - 1)];
            p.t = b.p.eye;
            p.r = Axes({-std::asin(std::clamp(b.p.look.z, -1.f, 1.f)) * 57.29578f,
                        std::atan2(b.p.look.y, b.p.look.x) * 57.29578f, 0});
        }
        Pose d = Inverse(Where(base)) * p;
        const float k = e.Num("targetscale", 1);
        d.t = d.t * (k > 0 ? k : 1);
        Put(to, Where(goal) * d);
    }

    void Loose(int i, F3 push) {
        State& s = st[i];
        if ((s.kind != Prop && s.kind != Item) || s.carried || ents[i].part < 0) return;
        s.frozen = false;
        s.vel = s.vel + push;
        s.falling = true;
    }

    // nothing holds it in place
    bool Movable(int i) const {
        const Entity& e = ents[i];
        const State& s = st[i];
        return s.kind == Prop && e.part >= 0 && s.alive && s.shown && !s.frozen && !s.carried && s.parent == -1 &&
               e.cls != "item_inventory_box" && !Pickable(i) && Size(i) < 160 && (e.name.empty() || !tied_.count(Low(e.name)));
    }

    bool Liftable(int i) const {
        return Movable(i) && Size(i) < 90 && !(st[i].flags & (ents[i].brush ? 0x202000 : 512));
    }

    // from its middle to just outside its box, along a flat direction
    F3 Edge(int i, F3 d) const {
        F3 a, b;
        Bounds(i, a, b);
        const F3 half = (b - a) * 0.5f;
        return d * (0.5f + std::min(half.x / std::max(std::abs(d.x), 1e-3f), half.y / std::max(std::abs(d.y), 1e-3f)));
    }

    // what stands on it falls
    void Topple(int i) {
        F3 lo, hi, a, b;
        Bounds(i, lo, hi);
        for (size_t k = 0; k < st.size(); ++k) {
            if (int(k) == i || st[k].falling || !(Movable(int(k)) || Pickable(int(k))) || st[k].carried) continue;
            Bounds(int(k), a, b);
            if (a.x > hi.x || b.x < lo.x || a.y > hi.y || b.y < lo.y || a.z < hi.z - 4 || a.z > hi.z + 6) continue;
            Loose(int(k), {});
            Topple(int(k));
        }
    }

    // bodies push it aside, or up when it's on their head
    bool Bump(int i, double dt) {
        if (!Movable(i)) return false;
        bool met = false;
        for (const Body& b : bodies) {
            if (!b.p.alive || !Inside(i, Low3(b) - F3{4, 4, 0}, High3(b) + F3{4, 4, 6})) continue;
            F3 lo, hi;
            Bounds(i, lo, hi);
            if (hi.z < b.p.feet.z + 4) continue;  // they stand on it
            met = true;
            const F3 mid = (lo + hi) * 0.5f;
            F3 d{mid.x - b.p.feet.x, mid.y - b.p.feet.y, 0}, step;
            if (Len(d) < 1) d = {b.p.look.x, b.p.look.y, 0};
            d = Norm(d);
            const F3 side = mid + Edge(i, d), by = d * (80 * float(dt));
            if (way(side, side + by + d) >= 1) step = by;
            if (lo.z > b.p.feet.z + 45) {
                const F3 up{0, 0, std::clamp(High3(b).z + 4 - lo.z, 0.f, 300 * float(dt))}, top{mid.x, mid.y, hi.z + 0.5f};
                if (way(top, top + up) >= 1) step = step + up;
            }
            if (Len(step) == 0) continue;
            Pose p = Where(i);
            p.t = p.t + step;
            Put(i, p);
        }
        if (met) {
            st[i].vel = {};
            st[i].falling = true;
        }
        return met;
    }

    void Fall(int i, double dt) {
        State& s = st[i];
        F3 a, b;
        Bounds(i, a, b);
        s.vel.z -= 800 * float(dt);
        const float drop = std::max(0.f, -s.vel.z * float(dt));
        // just outside the corners, or it would land on itself
        float room = floor({(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, a.z - 0.5f}, drop + 8);
        if (room >= 0) room += 2.5f;
        for (int k = 0; k < 4; ++k)
            if (const float r = floor({k & 1 ? b.x + 1 : a.x - 1, k & 2 ? b.y + 1 : a.y - 1, a.z + 6}, drop + 12);
                r >= 0 && (room < 0 || r - 4 < room))
                room = r - 4;
        Pose p = Where(i);
        F3 step = s.vel * float(dt);
        const F3 mid = (a + b) * 0.5f, flat{step.x, step.y, 0};
        if (Len(flat) > 0 && way(mid + Edge(i, Norm(flat)), mid + Edge(i, Norm(flat)) + flat) < 1) {
            s.vel.x = s.vel.y = step.x = step.y = 0;
        }
        if (s.vel.z <= 0 && room >= 0 && room - 2 <= drop) {
            step.z = 2 - room;
            s.vel = {};
            s.falling = false;
        }
        p.t = p.t + step;
        if (p.t.z < S.lo.z - 500) {
            Remove(i);
            return;
        }
        Put(i, p);
    }

    void Hurt(int i, float d, int who, int kind) {
        State& s = st[i];
        const Entity& e = ents[i];
        if (!s.alive) return;
        if (const auto f = Low(e.Get("damagefilter")); !f.empty())
            if (const int k = First(f, i); k >= 0 && !Filter(k, who, 0, kind)) return;
        if (s.kind == Button) {
            Fire(i, "ondamaged", who);
            if ((s.flags & 512) && !s.locked) Press(i, who);
            return;
        }
        if (s.kind == Npc) {
            act({.what = Act::Hurt, .ent = i, .a = d, .b = float(kind)});
            return;
        }
        Fire(i, "ontakedamage", who);
        Fire(i, "ondamaged", who);
        if (e.cls == "npc_bullseye") return;
        const bool proof = e.cls.starts_with("func_breakable") && ((s.flags & 1) || e.Num("material") == 7);
        if (proof || d < e.Num("minhealthdmg") || !Breakable(i)) {
            hit(i, false);
            return;
        }
        SetHealth(i, s.health - d, who);
        if (s.alive) hit(i, false);
    }

    void SetHealth(int i, float h, int who) {
        State& s = st[i];
        s.health = h;
        Fire(i, "onhealthchanged", who, 0, Str(std::clamp(h / std::max(1.f, ents[i].health), 0.f, 1.f)));
        if (h <= 0) Break(i, who);
    }

    void Break(int i, int who) {
        if (!st[i].alive) return;
        if (ents[i].part >= 0 && st[i].shown) hit(i, true);
        Fire(i, "onbreak", who);
        const F3 at = Middle(i);
        if (ents[i].part >= 0) Topple(i);
        const float boom = ents[i].Num(ents[i].brush ? "explodemagnitude" : "explodedamage"),
                    wide = ents[i].Num("exploderadius");
        Remove(i, false);
        if (boom > 0) Blast(at, boom, wide, who);
        for (size_t k = 0; k < st.size(); ++k)
            if (st[k].parent == i && st[k].alive) SetParent(int(k), -1);
    }

    void Blast(F3 at, float d, float wide, int who) {
        if (wide <= 0) wide = d * 2.5f;
        act({.what = Act::Explode, .at = at, .a = d, .b = wide});
        if (++blasts_ > 6) {
            --blasts_;
            return;
        }
        for (size_t k = 0; k < bodies.size(); ++k)
            if (const float r = Len(bodies[k].p.feet + F3{0, 0, 36} - at); bodies[k].p.alive && r < wide)
                Harm(int(k), d * (1 - r / wide), 64);
        for (size_t i = 0; i < st.size(); ++i)
            if (st[i].alive && (st[i].kind == Npc || Breakable(int(i))))
                if (const float r = Len(Middle(int(i)) - at); r < wide) Hurt(int(i), d * (1 - r / wide), who, 64);
        --blasts_;
    }

    void Harm(int player, float d, int kind) {
        const Body& b = bodies[player];
        if (!b.p.alive || b.god || (b.noFall && (kind & 32))) return;
        act({.what = Act::Hurt, .who = player, .a = d, .b = float(kind)});
    }

    double Wait(int i) {
        const Entity& e = ents[i];
        if (e.Num("userandomtime"))
            return std::max(0.05f, Random(e.Num("lowerrandombound"), e.Num("upperrandombound", 5)));
        return std::max(0.05f, e.Num("refiretime", 1));
    }

    bool PassFilter(int trigger, int who) const {
        const auto n = Low(ents[trigger].Get("filtername"));
        if (n.empty()) return true;
        const int f = First(n, trigger, who);
        return f < 0 || !ents[f].cls.starts_with("filter_") || Filter(f, who);
    }

    bool Filter(int f, int who, int depth = 0, int kind = 0) const {
        const Entity& e = ents[f];
        if (!depth) filters_ = 0;
        if (++filters_ > 2000) return false;  // filters of filters add up
        bool r = true;
        const std::string cls = who <= kPlayer ? "player"
                                : who >= 0     ? ents[who].cls
                                               : "",
                          name = who <= kPlayer ? bodies[std::min(size_t(Num(who)), bodies.size() - 1)].name
                                 : who >= 0     ? ents[who].name
                                                : "";
        if (e.cls == "filter_activator_name") {
            const auto want = Low(e.Get("filtername"));
            r = want == "!player" ? who <= kPlayer : !name.empty() && Match(want, name);
        } else if (e.cls == "filter_activator_class")
            r = Match(Low(e.Get("filterclass")), cls);
        else if (e.cls == "filter_damage_type")
            r = kind & int(e.Num("damagetype"));
        else if (e.cls == "filter_activator_model")
            r = who >= 0 && Low(e.Get("model")) == Low(ents[who].Get("model"));
        else if (e.cls == "filter_multi" && depth < 5) {
            const bool all = e.Num("filtertype") == 0;
            bool any = false;
            r = all;
            for (int k = 1; k <= 10; ++k) {
                char key[12];
                snprintf(key, 12, "filter%02d", k);
                if (const auto n = Low(e.Get(key)); !n.empty())
                    Each(n, f, who, [&](int g) {
                        const bool b = Filter(g, who, depth + 1, kind);
                        any = true;
                        r = all ? r && b : r || b;
                    });
            }
            r = r || !any;
        } else
            r = who <= kPlayer;
        const auto neg = Low(e.Get("negated"));
        return r != (neg == "1" || neg.starts_with("entities that d"));
    }

    bool Passes(int i, int who) const {
        const int f = st[i].flags;
        if (!(f & 64)) {
            if (who <= kPlayer) {
                if (!(f & 1)) return false;
            } else if (st[who].kind == Npc) {
                if (!(f & 2)) return false;
            } else if (!(f & (8 | 1024)))
                return false;
        }
        if (who <= kPlayer && (f & 32)) return false;  // for people in cars
        return PassFilter(i, who);
    }

    void Enter(int i, int who) {
        State& s = st[i];
        s.in.push_back(who);
        const std::string& c = ents[i].cls;
        Fire(i, "onstarttouch", who);
        if (s.in.size() == 1) Fire(i, "onstarttouchall", who);
        if (c == "trigger_hurt" && s.next <= 0) s.next = now;
        if (c == "trigger_look") s.since = 0, s.next = now;
    }

    void Leave(int i, int who) {
        State& s = st[i];
        std::erase(s.in, who);
        const std::string& c = ents[i].cls;
        if (c == "trigger_hurt" && std::find(s.hurt.begin(), s.hurt.end(), who) == s.hurt.end()) Sting(i, who, 0.5f);
        Fire(i, "onendtouch", who);
        if (s.in.empty()) Fire(i, "onendtouchall", who);
    }

    void Trigger(int i) {
        State& s = st[i];
        if (ents[i].part < 0) return;
        if (!s.on) {
            while (!s.in.empty()) Leave(i, s.in.back());
            s.fresh = true;
            return;
        }
        for (size_t k = 0; k < s.in.size();) {
            const int w = s.in[k];
            const bool gone = w <= kPlayer ? size_t(Num(w)) >= bodies.size() || !bodies[Num(w)].p.alive ||
                                                 !Inside(i, Low3(bodies[Num(w)]), High3(bodies[Num(w)]))
                                           : !st[w].alive || !Reaches(i, w);
            if (gone)
                Leave(i, w);
            else
                ++k;
        }
        const auto offer = [&](int w) {
            if (std::find(s.in.begin(), s.in.end(), w) == s.in.end() && Passes(i, w)) Enter(i, w);
        };
        for (size_t k = 0; k < bodies.size(); ++k)
            if (bodies[k].p.alive && Inside(i, Low3(bodies[k]), High3(bodies[k]))) offer(Who(int(k)));
        if (s.flags & (2 | 8 | 64 | 1024)) {
            for (int k : loose_)
                if (st[k].alive && (s.fresh || st[k].fresh || st[k].kind == Npc || st[k].carried) && Reaches(i, k))
                    offer(k);
            s.fresh = false;
        }
        if (s.in.empty()) {
            if (ents[i].cls == "trigger_hurt") s.next = 0;
            return;
        }
        Act1(i);
    }

    bool Reaches(int i, int thing) const {
        const State& t = st[thing];
        if (t.kind == Npc) return Inside(i, t.grip.t - F3{13, 13, 0}, t.grip.t + F3{13, 13, 70});
        if (ents[thing].part < 0) return false;
        F3 lo, hi;
        Bounds(thing, lo, hi);
        return lo.x <= hi.x && Inside(i, lo, hi);
    }

    bool Sting(int i, int who, float dt) {
        State& s = st[i];
        if (!Passes(i, who)) return false;
        const float d = s.harm * dt;
        const int kind = int(ents[i].Num("damagetype"));
        if (d < 0)
            act({.what = Act::Heal, .who = who <= kPlayer ? Num(who) : -1, .ent = who >= 0 ? who : -1, .a = -d});
        else if (who <= kPlayer)
            Harm(Num(who), d, kind);
        else
            Hurt(who, d, i, kind);
        s.hurt.push_back(who);
        Fire(i, who <= kPlayer ? "onhurtplayer" : "onhurt", who);
        return true;
    }

    void Act1(int i) {
        State& s = st[i];
        const Entity& e = ents[i];
        const std::string c = e.cls;
        const int who = s.in[0];
        if (c == "trigger_once") {
            Fire(i, "ontrigger", who);
            Remove(i, false);
        } else if (c == "trigger_multiple" || c == "trigger_infect") {
            if (now < s.next) return;
            float w = e.Num("wait", 0.2f);
            if (w == 0) w = 0.2f;
            Fire(i, "ontrigger", who);
            if (c == "trigger_infect") {
                w = 0.5f;
                for (int k : s.in)
                    if (k <= kPlayer && Random(0, 100) < e.Num("infect_chance", 100) * 0.5f)
                        act({.what = Act::Infect, .who = Num(k)});
            }
            if (w < 0)
                Remove(i, false);
            else
                s.next = now + w;
        } else if (c == "trigger_hurt") {
            if (now < s.next) return;
            s.next = now + 0.5;
            s.hurt.clear();
            int n = 0;
            for (int k : std::vector<int>(s.in)) n += Sting(i, k, 0.5f);
            if (e.Num("damagemodel") == 1 && n) {
                const float cap = e.Num("damagecap", 20);
                s.harm = std::min(s.harm * 2, cap);
            }
        } else if (c == "trigger_push") {
            F3 d;
            if (!Dir(i, "pushdir", d)) return;
            d = Turn(Where(i).r, d) * s.speed;
            for (int k : s.in)
                if (k <= kPlayer) {
                    if (s.flags & 128)
                        act({.what = Act::Teleport, .who = Num(k), .v = d, .b = 2});
                    else
                        bodies[Num(k)].push = bodies[Num(k)].push + d;
                } else if (st[k].kind == Prop && !st[k].falling)
                    Loose(k, d * 0.1f);
            if (s.flags & 128) Remove(i, false);
        } else if (c.starts_with("trigger_teleport")) {
            const int to = First(Low(e.Get("target")), i, who);
            if (to < 0) return;
            const int mark = First(Low(e.Get("landmark")), i, who);
            for (int k : std::vector<int>(s.in)) Move(k, to, mark, mark >= 0 || (s.flags & 32), i);
        } else if (c == "trigger_gravity") {
            for (int k : s.in)
                if (k <= kPlayer) bodies[Num(k)].gravity = e.Num("gravity", 1);
        } else if (c == "trigger_speed") {
            for (int k : s.in)
                if (k <= kPlayer) bodies[Num(k)].zone = std::clamp(s.speed, 0.f, 10.f);
        } else if (c == "trigger_nofalldamage") {
            for (int k : s.in)
                if (k <= kPlayer) bodies[Num(k)].noFall = true;
        } else if (c == "trigger_remove") {
            for (int k : std::vector<int>(s.in))
                if (k >= 0) Remove(k);
        } else if (c == "trigger_look") {
            const int at = First(Low(e.Get("target")), i, who);
            if (who > kPlayer || at < 0) return;
            const Body& b = bodies[Num(who)];
            const F3 d = Norm(Middle(at) - b.p.eye);
            if (Dot(d, b.p.look) < e.Num("fieldofview", 0.9f))
                s.since = 0;
            else if (s.since <= 0)
                s.since = now;
            const bool saw = s.since > 0 && now - s.since >= e.Num("looktime", 0.5f);
            const float t = e.Num("timeout");
            if (!saw && (t <= 0 || now - s.next < t)) return;
            Fire(i, saw ? "ontrigger" : "ontimeout", who);
            Remove(i, false);
        } else if (c == "trigger_allplayer") {
            size_t up = 0, in = 0;
            for (size_t k = 0; k < bodies.size(); ++k) {
                up += bodies[k].p.alive;
                in += std::find(s.in.begin(), s.in.end(), Who(int(k))) != s.in.end();
            }
            if (!up || in < up) return;
            Fire(i, "onallplayertrigger", who);
            Remove(i, false);
        } else if (c == "func_nmrih_extractionzone") {
            if (!extracting_ && nmo_) return;
            size_t up = 0, out = 0;
            for (int k : s.in)
                if (k <= kPlayer && !bodies[Num(k)].out) {
                    bodies[Num(k)].out = true;
                    Fire(i, "onplayerextracted", k);
                }
            for (auto& b : bodies) up += b.p.alive, out += b.p.alive && b.out;
            if (out >= up) Win();
        }
    }

    void Move(int who, int to, int mark, bool keep, int from) {
        const Pose at = Where(to);
        F3 off{};
        if (mark >= 0) off = (who <= kPlayer ? bodies[Num(who)].p.feet : Where(who).t) - Where(mark).t;
        const F3 goal = at.t + off;
        if (who <= kPlayer) {
            const F3 lo = Low3(bodies[Num(who)]) - bodies[Num(who)].p.feet,
                     hi = High3(bodies[Num(who)]) - bodies[Num(who)].p.feet;
            if (from >= 0 && Len(goal - bodies[Num(who)].p.feet) < 1 && Inside(from, goal + lo, goal + hi)) return;
            bodies[Num(who)].p.feet = goal;
            act({.what = Act::Teleport, .who = Num(who), .at = goal, .a = ToAngles(at).yaw, .b = keep ? 1.f : 0.f});
        } else if (st[who].kind == Npc) {
            st[who].grip.t = goal;
            act({.what = Act::Teleport, .ent = who, .at = goal, .a = ToAngles(at).yaw});
        } else {
            Pose p = keep ? Where(who) : at;
            p.t = goal;
            st[who].vel = {};
            Put(who, p);
        }
    }

    bool Pickable(int i) const {
        const Entity& e = ents[i];
        const State& s = st[i];
        if (e.part < 0 || e.cls == "item_inventory_box") return false;
        if (s.kind == Item || s.wanted) return true;
        if (s.kind != Prop || e.brush) return false;
        return !(s.flags & 8) && !s.frozen && Size(i) < 60 && (!e.name.empty() || Has(i, "onplayerpickup"));
    }

    bool Usable(int i) const {
        const State& s = st[i];
        const std::string& c = ents[i].cls;
        switch (s.kind) {
            case Hold:
                return s.on;
            case Button:
                return s.shown && ((s.flags & 1024) || !(s.flags & (256 | 512))) && (s.door != 2 || (s.flags & 32));
            case Wheel:
                return s.on && (s.flags & 1024);
            case Door:
                return c == "prop_door_rotating" ? !(s.flags & 32768) : (s.flags & 256) != 0;
            default:
                break;
        }
        if (!s.shown) return false;
        if (c == "item_inventory_box") return !s.goods.empty();
        if (c == "nmrih_health_station" || c == "nmrih_safezone_supply") return true;
        return Pickable(i) || (s.kind == Prop && Has(i, "onplayeruse"));
    }

    template <class F>
    int Ray(const Player& p, float reach, F ok, float slack = 3, float* at = nullptr) const {
        int best = -1;
        float bt = reach;
        const float o[3] = {p.eye.x, p.eye.y, p.eye.z}, d[3] = {p.look.x, p.look.y, p.look.z};
        for (size_t i = 0; i < st.size(); ++i) {
            if (ents[i].part < 0 || !st[i].alive || st[i].carried) continue;
            if (S.parts[ents[i].part].lo.x > S.parts[ents[i].part].hi.x) continue;
            F3 lo, hi;
            Bounds(int(i), lo, hi);
            float t0 = 0, t1 = bt;
            const float l[3] = {lo.x - slack, lo.y - slack, lo.z - slack},
                        h[3] = {hi.x + slack, hi.y + slack, hi.z + slack};
            for (int k = 0; k < 3 && t0 <= t1; ++k) {
                if (std::abs(d[k]) < 1e-6f) {
                    if (o[k] < l[k] || o[k] > h[k]) t0 = 1e9f;
                    continue;
                }
                float a = (l[k] - o[k]) / d[k], b = (h[k] - o[k]) / d[k];
                if (a > b) std::swap(a, b);
                t0 = std::max(t0, a);
                t1 = std::min(t1, b);
            }
            if (t0 <= t1 && t0 < bt && ok(int(i))) bt = t0, best = int(i);
        }
        if (at) *at = bt;
        return best;
    }

    void Hands(int player, double dt) {
        Body& b = bodies[player];
        const Player& p = b.p;
        const int me = Who(player);
        if (b.burn > now && now >= b.burnt) {
            b.burnt = now + 0.5;
            Harm(player, 5, 8);
        }
        if (b.carrying >= 0) {
            if (st[b.carrying].alive) return Lift(player, dt);
            b.carrying = -1;
        }
        if (!p.alive) {
            b.aim = -1;
            return;
        }
        if (b.ui >= 0 && Panel(player)) return;
        float at = 0;
        b.aim = Ray(p, 90, [&](int i) { return Usable(i); }, 3, &at);
        if (b.aim >= 0 && st[b.aim].kind == Door && st[b.aim].locked)  // weld spots sit inside the door
            if (const int k = Ray(p, at + 40, [&](int i) { return st[i].kind == Hold && Usable(i); }); k >= 0)
                b.aim = k;
        if (p.use && b.aim < 0 && !busy(player)) {
            const int k = Ray(p, 90, [&](int i) { return Liftable(i); }, 0, &at);
            if (k >= 0 && way(p.eye, p.eye + p.look * std::max(0.f, at - 1)) >= 1) return Take(player, k);
        }
        Use(player, dt);
        if (p.attack)
            if (const int t = Ray(p, p.reach, [&](int i) { return Breakable(i) || Hittable(i); }); t >= 0)
                Hurt(t, p.damage, me, p.kind);
        // buttons and doors that want to be touched, and floors that give way
        for (size_t i = 0; i < st.size(); ++i) {
            State& s = st[i];
            if (!s.alive || s.kind == Touch) continue;
            const bool door = s.kind == Door && (s.flags & 1024), button = s.kind == Button && (s.flags & 256),
                       weak = ents[i].cls == "func_breakable" && (s.flags & (2 | 4));
            if (!door && !button && !weak) continue;
            if (!Inside(int(i), Low3(b) - F3{2, 2, 3}, High3(b) + F3{2, 2, 1})) continue;
            if (weak)
                Break(int(i), me);
            else if (button) {
                if (s.door == 0) Press(int(i), me);
            } else if (s.locked) {
                if (now > s.next) Fire(int(i), "onlockeduse", me);
                s.next = now + 1;
            } else if (s.door == 0)
                SetDoor(int(i), true, me);
        }
    }

    // in front of their eyes, like the +use of source: use drops it, attack throws it
    void Lift(int player, double dt) {
        Body& b = bodies[player];
        const Player& p = b.p;
        const int i = b.carrying;
        const bool toss = p.keys & ~b.was & kAttack;
        b.was = p.keys;
        b.aim = -1;
        if (!p.alive || p.use || toss) return Drop(player, toss ? p.look * 400 : F3{});
        const float turn = std::atan2(p.look.y, p.look.x) * 57.29578f, up = std::clamp(p.look.z, -0.966f, 0.966f);
        const F3 flat = Norm({p.look.x, p.look.y, 0}) * std::sqrt(1 - up * up), dir{flat.x, flat.y, up}, mid = Middle(i);
        const float want = 40 + Size(i) * 0.5f, free = way(p.eye, p.eye + dir * want);
        const float room = want * free - (free < 1 ? Size(i) * 0.3f : 0);
        if (room < Size(i) * 0.5f + 8) return Drop(player, {});
        F3 step = p.eye + dir * room - mid;
        step = step * std::min(1.f, 1000 * float(dt) / std::max(Len(step), 1.f));
        State& s = st[i];
        s.grip.r = (Pose{Axes({0, turn - b.turn, 0}), {}} * s.grip).r;
        s.grip.t = s.grip.t + mid + step - Middle(i);  // it turns around its own middle
        b.turn = turn;
        Mark(i);
    }

    void Drop(int player, F3 push) {
        const int i = std::exchange(bodies[player].carrying, -1);
        st[i].carried = false;
        Loose(i, push);
        act({.what = Act::Carry, .who = player});
        Fire(i, "onplayerdrop", Who(player));
        Fire(i, "onphysgundrop", Who(player));
    }

    void Take(int player, int i) {
        Body& b = bodies[player];
        const int me = Who(player);
        State& s = st[i];
        Fire(i, "onplayerpickup", me);
        Fire(i, "onphysgunpickup", me);
        Fire(i, "onplayeruse", me);
        if (s.kind == Item && !s.wanted) {
            give(player, ents[i].cls);
            say("Picked up: " + Label(i));
            Remove(i, false);
            return;
        }
        Topple(i);
        const Pose w = Where(i);
        s.parent = -1;
        s.grip = w;
        s.local = {};
        s.carried = true;
        s.falling = false;
        Mark(i);
        b.carrying = i;
        b.aim = -1;
        b.was = b.p.keys;
        b.turn = std::atan2(b.p.look.y, b.p.look.x) * 57.29578f;
        act({.what = Act::Carry, .who = player, .a = 1});
    }

    float Length(int i) const {
        return ents[i].cls == "trigger_keypad" ? 1.5f : std::clamp(ents[i].Num("use_length", 5), 0.1f, 60.f);
    }

    void LetGo(int i) {
        State& s = st[i];
        if (s.user == -1) return;
        const int who = s.user;
        s.user = -1;
        if (!(s.flags & 8)) s.held = 0;  // 8 keeps what was done
        Fire(i, "onenduse", who);
    }

    void Use(int player, double dt) {
        Body& b = bodies[player];
        const Player& p = b.p;
        const int me = Who(player);
        for (size_t i = 0; i < st.size(); ++i)
            if (st[i].kind == Hold && st[i].user == me && (!p.useHeld || b.aim != int(i) || !st[i].on || !st[i].alive))
                LetGo(int(i));
        if (b.aim >= 0 && p.useHeld) {
            const int i = b.aim;
            State& s = st[i];
            if (s.kind == Wheel) {
                if (s.locked) {
                    if (p.use) Fire(i, "onuselocked", me);
                    return;
                }
                if (s.user == -1) {
                    if (!p.use) return;
                    s.user = me;
                    s.dir = s.open <= 0 ? 1 : s.open >= 1 ? -1 : -s.dir;
                    Fire(i, "onpressed", me);
                }
                s.since = now;
                return;
            }
            if (s.kind == Hold) {
                if (s.user == -1) {
                    if (!p.use && s.ran) return;  // done, let go first
                    s.ran = false;
                    s.user = me;
                    Fire(i, "onuse", me);
                }
                if (s.user != me) return;
                s.held += float(dt);
                if (s.held < Length(i)) return;
                s.held = 0;
                s.user = -1;
                s.ran = true;
                Fire(i, "ontrigger", me);
                if (s.flags & (ents[i].cls == "trigger_keypad" ? 2 : 4)) Remove(i, false);
                return;
            }
        }
        if (!p.use) return;
        if (b.aim >= 0) Touch1(b.aim, player);
    }

    void Touch1(int i, int player) {
        const int me = Who(player);
        State& s = st[i];
        const std::string c = ents[i].cls;
        if (c == "item_inventory_box" || c == "nmrih_safezone_supply") {
            Body& b = bodies[player];
            if (b.box >= 0 || now - b.shut < 0.5) return Shut(player);
            if (!s.ran) Fire(i, "onopen", me);
            s.ran = true;
            if (s.goods.empty()) return;
            if (box(player, i)) {
                b.box = i;
                b.had = s.goods.size();
            } else
                Take(player, i, s.goods.front());
            return;
        }
        if (c == "nmrih_health_station") {
            if (now < s.next) return;
            s.next = now + 1;
            act({.what = Act::Heal, .who = player, .a = 25});
            return;
        }
        if (s.kind == Button)
            Press(i, me);
        else if (s.kind == Door) {
            if (s.locked)
                Fire(i, "onlockeduse", me);
            else
                SetDoor(i, s.door == 0 || s.door == 3, me);
        } else if (Pickable(i))
            Take(player, i);
        else
            Fire(i, "onplayeruse", me);
    }

    void Take(int player, int i, std::string what) {
        auto& g = st[i].goods;
        const auto it = std::find(g.begin(), g.end(), what);
        if (it == g.end() || !take(player, what)) return;
        g.erase(it);
        Fire(i, "onplayertakeitem", Who(player));
    }

    void Shut(int player) {
        Body& b = bodies[player];
        if (b.box < 0) return;
        b.box = -1;
        b.shut = now;
        box(player, -1);
    }

    void Boxes() {
        for (size_t k = 0; k < bodies.size(); ++k) {
            Body& b = bodies[k];
            if (b.box < 0) continue;
            const State& s = st[b.box];
            if (!b.p.alive || !s.alive || s.goods.empty() || Len(Where(b.box).t - b.p.feet) > 190)
                Shut(int(k));
            else if (s.goods.size() != b.had) {
                b.had = s.goods.size();
                if (!box(int(k), b.box)) Shut(int(k));
            }
        }
    }

    // game_ui: the map reads the player's keys. false once they left
    bool Panel(int player) {
        Body& b = bodies[player];
        const int i = b.ui, me = Who(player), f = st[i].flags;
        const unsigned k = b.p.keys, was = b.was;
        b.was = k;
        if (!st[i].alive || ((f & 128) && b.p.use) || ((f & 256) && (k & kJump) && !(was & kJump))) {
            if (st[i].alive) Fire(i, "playeroff", me);
            if (f & 32) act({.what = Act::Freeze, .who = player, .a = 0});
            b.ui = -1;
            return false;
        }
        static const std::pair<Key, const char*> names[] = {{kForward, "forward"}, {kBack, "back"},
                                                            {kLeft, "moveleft"},   {kRight, "moveright"},
                                                            {kAttack, "attack"},   {kAttack2, "attack2"}};
        for (auto& [bit, n] : names)
            if ((k ^ was) & bit) Fire(i, ((k & bit ? "pressed" : "unpressed") + std::string(n)).c_str(), me);
        const auto axis = [&](unsigned plus, unsigned minus, const char* out) {
            const int a = !!(k & plus) - !!(k & minus);
            if (a != !!(was & plus) - !!(was & minus)) Fire(i, out, me, 0, std::to_string(a));
        };
        axis(kRight, kLeft, "xaxis");
        axis(kForward, kBack, "yaxis");
        axis(kAttack, 0, "attackaxis");
        axis(kAttack2, 0, "attack2axis");
        return true;
    }

    void Ask(int i) {
        const Pose w = Where(i);
        if (npcs && ents[i].cls != "npc_bullseye")
            act({.what = Act::Npc, .ent = i, .at = w.t, .a = ToAngles(w).yaw, .text = ents[i].cls});
        else if (!npcs && ents[i].cls.find("zombie") != std::string::npos)
            st[i].next = now + 3;  // nobody plays it: it dies so that the map goes on
    }

    int Alive3() const {
        int n = 0;
        for (auto& s : st) n += s.alive && s.kind == Npc;
        return n;
    }

    int Zombie(F3 at, float yaw, const char* cls, int maker) {
        if (Alive3() >= mostNpcs) return -1;
        int i = -1;
        for (size_t k = S.entities.size(); k < st.size() && i < 0; ++k)
            if (!st[k].alive && st[k].orig == -1 && now > st[k].calm + 1) i = int(k);
        if (i < 0) {
            i = int(st.size());
            copyOf_.push_back(-1);
            ents.push_back({});
            st.push_back({});
        } else
            Forget(byClass_, ents[i].cls, i);
        ents[i] = {};
        ents[i].cls = cls;
        ents[i].origin = at;
        ents[i].angles.yaw = yaw;
        st[i].orig = -1;
        Reset(i);
        st[i].grip = Spawned(i);
        st[i].maker = maker;
        Index(i);
        Spawn(i, false);
        return i;
    }

    void Lost(int i) {
        const int m = st[i].maker;
        st[i].calm = now;
        st[i].maker = -1;
        if (m < 0 || !st[m].alive) return;
        State& s = st[m];
        s.count = std::max(0, s.count - 1);
        ++s.dead;
        if (s.kind != Maker) return;
        if (!s.count) Fire(m, "onalllivechildrendead", m);
        if (!s.count && s.full) Fire(m, "onallspawneddead", m);
    }

    void Hatch(int i, bool wide) {  // npc_*_maker
        State& s = st[i];
        const Entity& e = ents[i];
        const float most = e.Num("maxnpccount", 1), live = e.Num("maxlivechildren", 5);
        const bool endless = s.flags & 32;
        if ((live > 0 && s.count >= live) || (!endless && s.wave >= most)) return;
        const Pose w = Where(i);
        if ((s.flags & 128) && seen(w.t + F3{0, 0, 50})) return;
        Pose at = w;
        if (const float r = e.Num("radius");
            r > 0 && (wide || (s.flags & 256) || e.cls == "npc_zombie_template_maker")) {
            bool ok = false;
            for (int k = 0; k < 10 && !ok; ++k) {
                const float a = Random(0, 6.2832f), far1 = Random(0, r);
                const F3 up = w.t + F3{0, 0, 36}, p = up + F3{std::cos(a) * far1, std::sin(a) * far1, 0};
                const float down = way(up, p) >= 1 ? floor(p, 200) : -1;
                if (ok = down >= 0 && !Crowded(p - F3{0, 0, down}, 25); ok) at.t = p - F3{0, 0, down};
            }
            if (!ok) return;
        } else if (const auto d = Low(e.Get("destinationgroup")); !d.empty()) {
            std::vector<int> spots;
            for (auto [a, b] = byClass_.equal_range("info_npc_spawn_destination"); a != b; ++a)
                if (st[a->second].alive && Low(ents[a->second].Get("parentname")).empty() &&
                    (Match(d, ents[a->second].name) || d == Low(ents[a->second].Get("groupname"))))
                    spots.push_back(a->second);
            if (!spots.empty()) at = Where(spots[Random(int(spots.size()))]);
        } else if (Crowded(w.t, 25))
            return;
        int made = -1;
        const auto t = Low(e.Get("templatename"));
        const int orig = t.empty() ? -1 : First1(t);
        if (orig >= 0) {
            if (Alive3() >= mostNpcs) return;
            made = Slot(orig, {});
            if (made < 0) return;
            Forget(byName_, ents[made].name, made);
            Forget(byClass_, ents[made].cls, made);
            ents[made] = S.entities[orig];
            Reset(made);
            st[made].grip = at;
            st[made].maker = i;
            Index(made);
            Spawn(made, false);
        } else
            made = Zombie(at.t, ToAngles(at).yaw,
                          e.Get("npctype").empty() ? "npc_nmrih_shamblerzombie" : Low(e.Get("npctype")).c_str(), i);
        if (made < 0) return;
        ++s.count;
        ++s.wave;
        s.dead = 0;
        Fire(i, "onspawnnpc", made);
        if (!endless && s.wave >= most) {
            s.full = true;
            Fire(i, "onallspawned", i);
        }
    }

    int First1(const std::string& t) const {  // hidden ones too
        for (int i : Find(t, -1, -1))
            if (i >= 0 && size_t(i) < S.entities.size() && !st[i].gone) return i;
        return -1;
    }

    const char* Breed(int area, int boss = -1) {  // the chances are times the usual ones
        const auto times = [&](const char* k) {
            return std::max(0.f, ents[area].Num(k, 1) < 0 ? 1 : ents[area].Num(k, 1));
        };
        const auto yet = [&](const char* k) { return boss < 0 || st[boss].wave >= ents[boss].Num(k); };
        if ((boss < 0 && st[area].ran) || !yet("first_runner_wave") || Random(0, 1) >= 0.075f * times("runner_chance"))
            return "npc_nmrih_shamblerzombie";
        return yet("first_child_wave") && Random(0, 1) < 0.5f * times("child_chance") ? "npc_nmrih_kidzombie"
                                                                                      : "npc_nmrih_runnerzombie";
    }

    bool Crowded(F3 at, float far1) const {
        for (int k : loose_)
            if (st[k].kind == Npc && st[k].alive && Len(st[k].grip.t - at) < far1) return true;
        for (auto& b : bodies)
            if (b.p.alive && Len(b.p.feet - at) < far1) return true;
        return false;
    }

    // the floor below a random point of a zone, not close to anybody and out of their sight
    bool Spot(int area, F3& at, bool blind = false) {
        if (ents[area].part < 0) return false;
        blind = blind || ents[area].Num("ignore_visibility") || st[area].empty;
        F3 lo, hi;
        Bounds(area, lo, hi);
        for (int k = 0; k < 4; ++k) {
            F3 p{Random(lo.x, hi.x), Random(lo.y, hi.y), Random(lo.z, hi.z)};
            const float down = floor(p, 2048);
            if (down < 0) continue;
            p.z -= down;
            if (way(p + F3{0, 0, 2}, p + F3{0, 0, 72}) < 1 || Crowded(p, 25) || Barred(p) || !walk(p)) continue;
            if (now >= 6) {
                float near1 = 1e9f;
                for (auto& b : bodies)
                    if (b.p.alive) near1 = std::min(near1, std::hypot(b.p.feet.x - p.x, b.p.feet.y - p.y));
                if (near1 <= 550 || (near1 >= 2000 && !waves_) || (!blind && seen(p + F3{0, 0, 50}))) continue;
            }
            at = p;
            return true;
        }
        return false;
    }

    bool Barred(F3 p) const {
        for (auto [a, b] = byClass_.equal_range("func_no_zombie_spawn"); a != b; ++a) {
            const int i = a->second;
            if (!st[i].alive || !st[i].on || ents[i].part < 0) continue;
            F3 lo, hi;
            Bounds(i, lo, hi);
            if (p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y && p.z >= lo.z && p.z <= hi.z) return true;
        }
        return false;
    }

    // how many a func_zombie_spawn should hold: a tenth from 1500 units away, all of them from 500
    void Fill(int i) {
        State& s = st[i];
        if (!npcs || waves_ || now < s.next || ents[i].part < 0) return;
        s.next = now + 1;
        F3 lo, hi;
        Bounds(i, lo, hi);
        const Entity& e = ents[i];
        if (!s.full) {
            s.full = true;
            s.wave = int(std::clamp((hi.y - lo.y) * (hi.x - lo.x) * 0.000041500665f, 1.f, 30.f) * e.Num("spawn_density", 1));
            if (s.wave <= 1) s.wave = 1 + Random(2);
        }
        float near1 = 1e9f;
        for (auto& b : bodies)
            if (b.p.alive) {
                const F3 q = b.p.feet,
                         c{std::clamp(q.x, lo.x, hi.x), std::clamp(q.y, lo.y, hi.y), std::clamp(q.z, lo.z, hi.z)};
                near1 = std::min(near1, Len(q - c));
            }
        const float share = 0.1f + 0.9f * (1000 - std::clamp(near1, 500.f, 1000.f)) / 500;
        if (near1 < 1500) s.goal = float(int(s.wave * share));
        const bool big = s.wave >= 15 || e.Num("ignore_room_size");
        if (near1 <= 160) {
            if (!s.ran)
                s.ran = true, s.since = now;
            else if (!big && s.on && now > s.since + 2.5 && now > 9) {  // small rooms stop once somebody is in
                s.wave -= std::max(0, int(s.goal) - s.count - s.dead);
                s.goal = float(int(s.wave * share));
            }
        }
        if (now >= s.calm) {
            s.calm = now + 15;
            const float own = e.Num("spawn_regen_target", -1), regen = own >= 0 ? own : big ? 0.6f : 0.f;
            if (regen > 0 && s.dead > int(s.wave - s.wave * regen))
                s.dead -= std::min(s.dead, std::max(1, int(s.wave * 0.135f)));
        }
        if (near1 > 2500 && s.count > 0) {  // too far: make room elsewhere
            s.goal = 0;
            for (size_t k = 0; k < st.size(); ++k)
                if (st[k].alive && st[k].kind == Npc && st[k].maker == i) {
                    bool far1 = true;
                    for (auto& b : bodies) far1 &= Len(b.p.feet - st[k].grip.t) > 2000;
                    if (!far1) continue;
                    Remove(int(k));
                    --s.dead;
                }
        }
    }

    // the zones take turns, two zombies at a time
    void Populate() {
        if (!npcs || now < hatch_) return;
        std::vector<int> areas;
        for (size_t k = 0; k < st.size(); ++k)
            if (st[k].kind == Area && st[k].on && st[k].alive) areas.push_back(int(k));
        int most = 85;
        bool on = !waves_, held = false;
        for (auto [a, b] = byClass_.equal_range("overlord_zombie_helper"); a != b; ++a) {
            if (const int own = int(ents[a->second].Num("max_zombie_count")); own > 0) most = std::min(most, own);
            on = on && !(st[a->second].flags & 1);
            held = held || !st[a->second].on;
        }
        int here = 0;
        for (int k : loose_) here += st[k].kind == Npc && st[k].alive && st[k].orig == -1;
        int room = std::min(most - here, mostNpcs - Alive3()), made = 0;
        const auto put = [&](int area, int maker, bool blind) {
            F3 at;
            if (made >= 2 || room <= 0 || !Spot(area, at, blind)) return false;
            if (Zombie(at, Random(-180, 180), Breed(area), maker) < 0) return false;
            ++made;
            --room;
            return true;
        };
        if (areas.empty() || held) return;
        for (size_t k = 0; k < owed_.size() && k < 8; ++k) {
            Owed o = owed_.front();
            owed_.pop_front();
            const int area = o.area >= 0 ? o.area : areas[Random(int(areas.size()))];
            for (int n = 0; n < 2 && o.left > 0; ++n) o.left -= put(area, -1, o.blind);
            if (o.left > 0 && (o.area < 0 || st[area].on)) owed_.push_back(o);
        }
        const int from = Random(int(areas.size()));
        for (size_t n = 0; on && n < areas.size() && made < 2; ++n) {
            const int k = areas[(from + n) % areas.size()];
            for (int need = std::min(2, int(st[k].goal) - st[k].count - st[k].dead); need > 0; --need)
                st[k].count += put(k, k, false);
        }
        hatch_ = now + (made ? 0.07 : 0.27);
    }

    void Swarm(int area, int n, bool blind = false) {
        if (n > 0) owed_.push_back({area, n, blind});
        if (owed_.size() > 64) owed_.pop_front();
    }

    // overlord_wave_controller: the survival maps
    void Wave(int i) {
        State& s = st[i];
        const Entity& e = ents[i];
        waves_ = true;
        if (!s.on || now < s.next || done_ || extracting_ || s.full) return;
        s.next = now + 0.5;
        if (s.held > 0) {  // the wave runs: held is how many are still to come
            const float cap = std::min(e.Num("spawn_cap", 60), float(mostNpcs));
            std::vector<int> areas;
            for (size_t k = 0; k < st.size(); ++k)
                if (st[k].kind == Area && st[k].on && st[k].alive) areas.push_back(int(k));
            if (areas.empty() || !npcs) {
                s.held = 0;
                s.calm = now + 20;
                return;
            }
            for (int k = 0; k < 3 && s.held > 0 && s.count < cap; ++k) {
                const int a = areas[Random(int(areas.size()))];
                F3 at;
                if (!Spot(a, at) || Zombie(at, Random(-180, 180), Breed(a, i), i) < 0) break;
                ++s.count;
                --s.held;
            }
            if (s.held <= 0) s.calm = now;
            return;
        }
        if (s.wave) {
            if (s.count > 0 || now < s.calm) return;
            if (!s.empty) {  // everybody is dead
                s.empty = true;
                Fire(i, "onwavecomplete", i);
                const int last = int(e.Num("ending_wave"));
                if (last > 0 && s.wave >= last) {
                    s.full = true;
                    if (e.Num("use_custom_win"))
                        Fire(i, "oncustomwinbegin", i);
                    else {
                        int point = -1;
                        for (auto [a, b] = byClass_.equal_range("nmrih_extract_point"); a != b; ++a) point = a->second;
                        Extract(point);
                    }
                    return;
                }
                s.next = now + 12;
                return;
            }
        }
        ++s.wave;
        s.empty = false;
        s.held = std::max(1.f, e.Num("initial_spawn", 10) + e.Num("zombie_increment", 5) * (s.wave - 1));
        say("Wave " + std::to_string(s.wave));
        Fire(i, "onnewwave", i, 0, std::to_string(s.wave));
        const int every = int(e.Num("resupply_freq"));
        if (every > 0 && s.wave > 1 && (s.wave - 1) % every == 0) Fire(i, "onresupplywave", i);
    }

    void Order(int who, const std::string& in, const std::string& param, int by) {
        const int n = Num(who);
        if (size_t(n) >= bodies.size()) return;
        Body& b = bodies[n];
        float v = 0;
        const bool number = Numbers(param, &v, 1);
        if (in == "sethealth") {
            if (number) act({.what = Act::Health, .who = n, .a = v});
        } else if (in == "addhealth") {
            if (number) act({.what = Act::Heal, .who = n, .a = v});
        } else if (in == "removehealth") {
            if (number) Harm(n, v, 0);
        } else if (in == "ignite" || in == "ignitelifetime" || in == "ignitehitboxfirescale")
            b.burn = now + (number && v > 0 ? v : 5);
        else if (in == "extinguish")
            b.burn = 0;
        else if (in == "setdamagefilter")
            b.god = !param.empty();
        else if (in == "addoutput") {
            const size_t sp = param.find(' ');
            if (sp == param.npos) return;
            const std::string k = Low(param.substr(0, sp)), val = param.substr(sp + 1);
            float f[3]{};
            const bool one = Numbers(val, f, 1), three = Numbers(val, f, 3);
            if (k == "targetname")
                Rename(who, Low(val));
            else if (k == "health" && one)
                act({.what = Act::Health, .who = n, .a = f[0]});
            else if (k == "gravity" && one)
                b.gravity = f[0];
            else if ((k == "speed" || k == "m_fllaggedmovementvalue") && one)
                b.speed = std::clamp(f[0], 0.f, 10.f);
            else if ((k == "basevelocity" || k == "velocity") && three)
                act({.what = Act::Teleport, .who = n, .v = {f[0], f[1], f[2]}, .b = 2});
            else if (k == "origin" && three)
                act({.what = Act::Teleport, .who = n, .at = {f[0], f[1], f[2]}, .b = 1});
            else if (k == "movetype" && one)
                act({.what = Act::Freeze, .who = n, .a = f[0] == 0 ? 1.f : 0.f});
        } else if (in == "disablemotion" || in == "enablemotion")
            act({.what = Act::Freeze, .who = n, .a = in == "disablemotion" ? 1.f : 0.f});
        (void)by;
    }

    void Noise(int i, bool on) {
        State& s = st[i];
        const Entity& e = ents[i];
        s.ran = on;
        if (!on) {
            act({Act::Quiet, -1, i});
            return;
        }
        const std::string f = SoundName(e.Get("message"));
        if (f.empty()) return;
        const auto from = Low(e.Get("sourceentityname"));
        const int src1 = from.empty() ? i : First(from, i);
        const float vol = s.value > 0 ? s.value : e.Num("health", 10);
        act({.what = Act::Sound,
             .ent = i,
             .at = Where(src1 >= 0 ? src1 : i).t,
             .a = std::clamp(vol / 10, 0.f, 1.f),
             .b = s.flags & 1 ? 0.f : std::max(100.f, e.Num("radius", 1250)),
             .text = f});
        if (s.flags & 32) s.ran = false;  // plays once
    }

    void Speak(int i, int who) {  // game_text and friends
        const Entity& e = ents[i];
        const bool hint = e.cls == "env_instructor_hint";
        const std::string t = Words(e.Get(hint ? "hint_caption" : "message"));
        float c[3] = {255, 255, 255};
        Numbers(e.Get(hint ? "hint_color" : "color"), c, 3);
        const float hold = hint ? e.Num("hint_timeout") : e.Num("holdtime", 4) + e.Num("fadein") + e.Num("fadeout");
        const bool all = hint || e.cls == "point_message" || (st[i].flags & 1) || who > kPlayer;
        act({.what = Act::Text,
             .who = all ? -1 : Num(who),
             .at = {e.Num("x", 0.5f), e.Num("y", hint ? 0.7f : 0.6f), 0},
             .v = {c[0] / 255, c[1] / 255, c[2] / 255},
             .a = hold > 0 ? hold
                  : hint   ? 10.f
                           : 4.f,
             .text = t,
             .name = hint ? "hint" : "text" + std::to_string(int(e.Num("channel", 1)))});
    }

    void Case(int i, int pick, int who) {
        char o[16];
        snprintf(o, 16, "oncase%02d", pick);
        Fire(i, o, who);
    }

    void Compare(int i, int who) {
        const float w = ents[i].Num("comparevalue");
        const State& s = st[i];
        const auto v = Str(s.value);
        Fire(i, s.value == w ? "onequalto" : "onnotequalto", who, 0, v);
        if (s.value < w) Fire(i, "onlessthan", who, 0, v);
        if (s.value > w) Fire(i, "ongreaterthan", who, 0, v);
    }

    void Listeners(int branch) {  // logic_branch_listener
        for (auto [a, b] = byClass_.equal_range("logic_branch_listener"); a != b; ++a) Listen(a->second, branch);
    }

    void Listen(int i, int only) {
        if (!st[i].alive) return;
        int yes = 0, no = 0;
        bool mine = only < 0;
        for (int k = 1; k <= 16; ++k) {
            char key[12];
            snprintf(key, 12, "branch%02d", k);
            if (const auto n = Low(ents[i].Get(key)); !n.empty())
                Each(n, i, -1, [&](int l) {
                    ++(st[l].value != 0 ? yes : no);
                    mine |= l == only;
                });
        }
        if (mine && yes + no) Fire(i, !no ? "onalltrue" : !yes ? "onallfalse" : "onmixed", i);
    }

    void Count(int i, const std::string& in, float v, bool number, int who) {  // math_counter
        State& s = st[i];
        const Entity& e = ents[i];
        if (in == "sethitmax" || in == "sethitmin" || in == "setmaxvaluenofire" || in == "setminvaluenofire") {
            SetKey(i, in.find("max") != in.npos ? "max" : "min", Str(v));
            return;
        }
        if (in == "getvalue") {
            Fire(i, "ongetvalue", who, 0, Str(s.value));
            return;
        }
        if (!s.on) return;
        const float hi = e.Num("max"), lo = e.Num("min"), was = s.value;
        const bool limits = hi != 0 || lo != 0;
        if (in == "add")
            s.value += v;
        else if (in == "subtract")
            s.value -= v;
        else if (in == "setvalue" || in == "setvaluenofire")
            s.value = v;
        else if (in == "multiply")
            s.value *= v;
        else if (in == "divide")
            s.value = v != 0 ? s.value / v : s.value;
        else
            return;
        (void)number;
        const float raw = s.value;
        if (limits) s.value = std::clamp(s.value, std::min(lo, hi), std::max(lo, hi));
        if (in == "setvaluenofire") return;
        if (limits) {
            if (raw >= hi) {
                if (!s.full) Fire(i, "onhitmax", who);
                s.full = true;
            } else {
                if (s.full) Fire(i, "onchangedfrommax", who);
                s.full = false;
            }
            if (raw <= lo) {
                if (!s.empty) Fire(i, "onhitmin", who);
                s.empty = true;
            } else {
                if (s.empty) Fire(i, "onchangedfrommin", who);
                s.empty = false;
            }
        }
        if (s.value != was || !s.ran) Fire(i, "outvalue", who, 0, Str(s.value));
        s.ran = true;
    }

    void Rekey(int i, const std::string& k, const std::string& v, int who) {
        State& s = st[i];
        float f[3]{};
        const bool one = Numbers(v, f, 1), three = Numbers(v, f, 3);
        if (k == "targetname") {
            Rename(i, Low(v));
            return;
        }
        SetKey(i, k, k == "parentname" || k == "target" ? Low(v) : v);
        Pose p = Where(i);
        if (k == "origin" && three) {
            p.t = {f[0], f[1], f[2]};
            Put(i, p);
        } else if (k == "angles" && three) {
            p.r = Axes({f[0], f[1], f[2]});
            Put(i, p);
        } else if (k == "health" && one)
            s.health = f[0];
        else if (k == "spawnflags" && one)
            s.flags = int(f[0]);
        else if (k == "speed" && one)
            s.speed = f[0];
        else if (k == "damage" && one)
            s.harm = f[0];
        else if (k == "solid" && one) {
            s.solid = f[0] != 0;
            s.dirty = true;
        } else if (k == "parentname")
            Attach(i);
        (void)who;
    }

    void Input(int i, const std::string& in, const std::string& param, int who) {
        State& s = st[i];
        const std::string c = ents[i].cls;
        float v = 0;
        const bool number = Numbers(param, &v, 1);
        // a template works on after its things are gone, but not after itself
        if (!s.alive) return;
        if (in == "kill" || in == "killhierarchy" || in == "fadeandkill") {
            Remove(i);
            return;
        }
        if (in.starts_with("fireuser")) {
            Fire(i, ("onuser" + in.substr(8)).c_str(), who);
            return;
        }
        if (in == "addoutput") {
            const size_t sp = param.find(' ');
            if (sp == param.npos) return;
            const std::string k = Low(param.substr(0, sp));
            std::string val = param.substr(sp + 1);
            if (val.find(':') != val.npos) {
                std::replace(val.begin(), val.end(), ':', ',');
                if (ents[i].keys.size() < 400) ents[i].keys.push_back({k, val});
            } else
                Rekey(i, k, val, who);
            return;
        }
        if (in == "setparent") {
            const auto p = Find(Low(param), i, who);
            if (!p.empty() && p[0] != i) SetParent(i, p[0]);
            return;
        }
        if (in == "setparentattachment") {
            if (s.parent != -1) {
                s.grip = {};
                Mark(i);
            }
            return;
        }
        if (in == "clearparent") {
            SetParent(i, -1);
            return;
        }
        if (in == "alpha" || in == "color") {
            if (in == "alpha" && number && ents[i].part >= 0) {
                s.shown = v > 20;
                s.dirty = true;
            }
            return;
        }
        if (in == "setdamagefilter") {
            SetKey(i, "damagefilter", param);
            return;
        }
        if (in == "use") {
            if (who <= kPlayer || s.kind == Button || s.kind == Door) Touch1(i, who <= kPlayer ? Num(who) : 0);
            return;
        }
        if (in == "cancelpending") {
            Cancel(i);
            if (c == "logic_relay") s.next = 0;
            return;
        }
        if (in == "lock" || in == "unlock") {
            s.locked = in == "lock";
            return;
        }
        if (in == "ignite" || in == "ignitelifetime") {
            if (s.kind == Npc)
                Hurt(i, 1000, who, 8);
            else if (Breakable(i))
                queue_.emplace(now + 5, Event{"!self", "break", "", who, i});
            return;
        }
        if (Breakable(i) || s.kind == Npc) {
            if (in == "sethealth" && number) {
                if (s.kind == Npc)
                    act({.what = Act::Health, .ent = i, .a = v});
                else
                    SetHealth(i, v, who);
                return;
            }
            if ((in == "addhealth" || in == "removehealth") && number) {
                if (s.kind == Npc)
                    act({.what = in == "addhealth" ? Act::Heal : Act::Hurt, .ent = i, .a = v});
                else
                    SetHealth(i, s.health + (in == "addhealth" ? v : -v), who);
                return;
            }
        }
        if (in == "break") {
            Break(i, who);
            return;
        }
        if (in == "disablecollision" || in == "enablecollision") {
            s.solid = in == "enablecollision";
            s.dirty = true;
            return;
        }
        switch (s.kind) {
            case Door:
                if (in == "open" || in == "openawayfrom") {
                    if (!s.locked) SetDoor(i, true, in == "open" || param.empty() ? who : Whom(param, i, who));
                } else if (in == "close")
                    SetDoor(i, false, who);
                else if (in == "toggle") {
                    if (!s.locked) SetDoor(i, s.door == 0 || s.door == 3, who);
                } else if (in == "setspeed" && number)
                    s.speed = std::max(1.f, v);
                else if (in == "setrotationdistance" && number)
                    SetKey(i, "distance", param);
                return;
            case Linear:
                if (in == "open")
                    Glide(i, 1);
                else if (in == "close")
                    Glide(i, 0);
                else if (in == "setposition" && number)
                    Glide(i, v);
                else if (in == "setspeed" && number)
                    s.speed = v;
                return;
            case Button:
                if (in == "press")
                    Press(i, who, true);
                else if (in == "pressin") {
                    if (s.door == 0) Press(i, who);
                } else if (in == "pressout") {
                    if (s.door == 2) Press(i, who, true);
                }
                return;
            case Wheel:
                if (in == "setposition" && number) {
                    s.goal = std::clamp(v, 0.f, 1.f);
                    s.ran = true;
                } else if (in == "setpositionimmediately" && number) {
                    s.open = s.goal = std::clamp(v, 0.f, 1.f);
                    s.fresh = true;
                } else if (in == "enable" || in == "disable")
                    s.on = in == "enable";
                else if (in.starts_with("_"))
                    s.frozen = in.starts_with("_dis");
                return;
            case Spin: {
                const int was = s.dir;
                if (in == "start" || in == "startforward" || in == "startbackward") {
                    s.goal = 1;
                    if (in != "start") s.dir = in == "startforward" ? 1 : -1;
                } else if (in == "stop" || in == "stopatstartpos") {
                    s.goal = 0;
                    if (in == "stopatstartpos") s.angle = 0;
                } else if (in == "toggle")
                    s.goal = s.goal > 0 ? 0.f : 1.f;
                else if (in == "reverse")
                    s.dir = -was;
                else if (in == "setspeed" && number) {
                    s.goal = std::clamp(std::abs(v), 0.f, 1.f);
                    if (v < 0) s.dir = -1;
                }
                return;
            }
            case Train: {
                const bool still = s.speed <= 0;
                const int dir = s.dir;
                if (in == "startforward" || in == "startbackward") {
                    s.dir = in == "startforward" ? 1 : -1;
                    s.speed = s.value;
                } else if (in == "resume")
                    s.speed = s.harm > 0 ? s.harm : s.value;
                else if (in == "stop") {
                    if (!still) s.harm = s.speed;
                    s.speed = 0;
                } else if (in == "toggle") {
                    if (still)
                        s.speed = s.value;
                    else
                        s.speed = 0;
                } else if (in == "reverse")
                    s.dir = -s.dir;
                else if (in == "setspeed" && number)
                    s.speed = std::clamp(v, 0.f, 1.f) * s.value;
                else if (in == "setspeedreal" && number)
                    s.speed = std::clamp(v, 0.f, s.value);
                else if ((in == "setspeeddir" || in == "setspeeddiraccel") && number) {
                    s.dir = v < 0 ? -1 : 1;
                    s.speed = std::min(1.f, std::abs(v)) * s.value;
                } else if (in == "teleporttopathtrack") {
                    if (const int t = First(Low(param), i); t >= 0) {
                        Pose p = Where(i);
                        p.t = Rail(i, t);
                        s.track = t;
                        s.calm = -1;
                        Steer(i, p, true);
                        Put(i, p);
                        Fire(t, "onteleport", i);
                    }
                } else
                    return;
                if (dir != s.dir && s.track >= 0 && s.speed > 0) {  // between two stops: the one ahead is now behind
                    if (s.count >= 0 && Len(Where(i).t - Rail(i, s.track)) > 1) s.track = s.count;
                }
                if (dir != s.dir) s.calm = -1;
                if (still && s.speed > 0) {
                    s.calm = -1;
                    Fire(i, "onstart", i);
                }
                return;
            }
            case OldTrain:
                if (in == "start" || in == "startforward" || in == "toggle" || in == "resume")
                    s.speed = in == "toggle" && s.speed > 0 ? 0 : s.value;
                else if (in == "stop")
                    s.speed = 0;
                return;
            case Prop:
                if (in == "enablemotion") {
                    const bool was = s.frozen;
                    s.frozen = false;
                    if (was) {
                        Fire(i, "onmotionenabled", who);
                        Loose(i, {});
                    }
                } else if (in == "disablemotion") {
                    s.frozen = true;
                    s.falling = false;
                    s.vel = {};
                } else if (in == "wake") {
                    if (!s.frozen) Loose(i, {});
                } else if (in == "additem") {
                    if (!param.empty() && s.goods.size() < 40) s.goods.push_back(Low(param));
                } else if (in == "removeallitems")
                    s.goods.clear();
                else if (in == "randomizecontents") {
                    s.goods.clear();
                    Stock(s, 8);
                } else if (in.starts_with("addrandom")) {
                    const auto& p = Pool(in == "addrandomweapon" ? 0 : in == "addrandomgear" ? 2 : 3);
                    for (int k = 0; k < std::clamp(int(v), 1, 8); ++k) s.goods.push_back(p[Random(int(p.size()))]);
                }
                return;
            case Maker:
                if (in == "spawn" || in == "spawnnpcinradius" || in == "spawnnpcinline")
                    Hatch(i, in.ends_with("radius"));
                else if (in == "spawnmultiple")
                    for (int k = 0; k < std::clamp(int(v), 1, 20); ++k) Hatch(i, false);
                else if (in == "enable" || in == "disable" || in == "toggle") {
                    s.on = in == "toggle" ? !s.on : in == "enable";
                    s.next = now;
                } else if (in == "setmaxchildren")
                    SetKey(i, "maxnpccount", param), s.full = false;
                else if (in == "addmaxchildren")
                    SetKey(i, "maxnpccount", Str(ents[i].Num("maxnpccount") + v)), s.full = false;
                else if (in == "setmaxlivechildren")
                    SetKey(i, "maxlivechildren", param);
                else if (in == "setspawnfrequency") {
                    SetKey(i, "spawnfrequency", param);
                    s.next = now + v;
                } else if (in == "changedestinationgroup")
                    SetKey(i, "destinationgroup", param);
                return;
            case Area:
                if (in == "inputenable" || in == "enable")
                    s.on = true;
                else if (in == "inputdisable" || in == "disable")
                    s.on = false;
                else if (in == "inputinstantspawn")
                    Swarm(i, number ? int(v) : 0);
                else if (in == "inputsetspawndensity") {
                    SetKey(i, "spawn_density", param);
                    s.full = false;
                } else if (in == "inputsetspawnregentarget" || in == "inputsetregentarget")
                    SetKey(i, "spawn_regen_target", param);
                else if (in == "inputsetignorevisibility")
                    s.empty = v != 0;
                return;
            case Clock:
                if (in == "starttimer")
                    s.ran = true, shownLeft_ = -1;
                else if (in == "stoptimer")
                    s.ran = false;
                else if (in == "settime" && number)
                    s.held = v;
                else if (in == "showtimer" || in == "hidetimer") {
                    s.shown = in == "showtimer";
                    shownLeft_ = -1;
                    if (!s.shown) act({.what = Act::Text, .name = "timer"});
                }
                return;
            case Waves:
                if (in == "inputcustomwincomplete")
                    Win();
                else if (in == "inputcustomwinfailed")
                    Fail("Mission failed.");
                else if (in == "inputpause" || in == "inputunpause")
                    s.on = in == "inputunpause";
                else if (in == "inputstartwaves")
                    s.next = now;
                return;
            case Follow:
                if (in == "setmeasuretarget")
                    SetKey(i, "measuretarget", param);
                else if (in == "setmeasurereference")
                    SetKey(i, "measurereference", param);
                else if (in == "settarget")
                    SetKey(i, "target", param);
                else if (in == "settargetreference")
                    SetKey(i, "targetreference", param);
                else if (in == "settargetscale")
                    SetKey(i, "targetscale", param);
                break;
            case Touch:
                if (in == "touchtest") {
                    Fire(i, s.in.empty() ? "onnottouching" : "ontouching", who);
                    return;
                }
                if (in == "setdamage" && number) s.harm = v;
                if (in == "pitch" || in == "disableandendtouch") s.on = false;
                break;
            case Hold:
                if (in == "inputsetcode") SetKey(i, "code", param);
                break;
            case Timer:
                if (in == "firetimer")
                    Fire(i, "ontimer", who);
                else if (in == "refiretime" && number) {
                    SetKey(i, "refiretime", param);
                    s.next = now + Wait(i);
                } else if (in == "resettimer")
                    s.next = now + Wait(i);
                else if (in == "lowerrandombound" || in == "upperrandombound" || in == "userandomtime")
                    SetKey(i, in, param);
                else if (in == "addtotimer" || in == "subtractfromtimer")
                    s.next += in == "addtotimer" ? v : -v;
                break;
            default:
                break;
        }
        if (c == "logic_branch") {
            const float was = s.value;
            if (in.starts_with("setvalue")) s.value = v != 0;
            if (in.starts_with("toggle")) s.value = s.value == 0;
            if (in.ends_with("test")) Fire(i, s.value != 0 ? "ontrue" : "onfalse", who);
            if (s.value != was) Listeners(i);
            return;
        }
        if (c == "logic_branch_listener") {
            if (in == "test") Listen(i, -1);
            return;
        }
        if (c == "logic_relay" && in == "trigger") {
            if (!s.on || now < s.next) return;
            if (!(s.flags & 2)) s.next = now + Longest(i, "ontrigger");  // until its last output went out
            Fire(i, "ontrigger", who);
            if (s.flags & 1) s.alive = false;
            return;
        }
        if (c == "func_brush" || c == "func_wall_toggle" || c.starts_with("prop_dynamic") ||
            c.starts_with("prop_physics")) {
            if (in == "enable" || in == "disable" || in == "toggle") {
                s.on = in == "toggle" ? !s.on : in == "enable";
                s.shown = s.on;
                const float solid = ents[i].Num("solidity");
                s.solid = c != "func_brush" ? s.on : solid == 2 || (solid != 1 && s.on);
                s.dirty = true;
            }
            return;
        }
        if (in == "enable" || in == "inputenable" || in == "turnon" || in == "disable" || in == "inputdisable" ||
            in == "turnoff" || in == "toggle" || in == "enablepath" || in == "disablepath") {
            const bool on =
                in == "toggle" ? !s.on : in == "enablepath" || in == "enable" || in == "inputenable" || in == "turnon";
            if (on && !s.on && s.kind == Timer) s.next = now + Wait(i);
            s.on = on;
            if (c == "path_track" && on) s.flags &= ~1;
            if (c == "point_viewcontrol" || c == "point_viewcontrol_multiplayer")
                act({.what = Act::Camera,
                     .who = c == "point_viewcontrol" ? Num(std::min(who, kPlayer)) : -1,
                     .ent = i,
                     .at = Where(i).t,
                     .v = Look3(i),
                     .a = on ? 1.f : 0.f,
                     .b = s.flags & 8 ? 0.f : ents[i].Num("wait", 10)});
            return;
        }
        if (c == "math_counter")
            Count(i, in, v, number, who);
        else if (c == "logic_case")
            Choose(i, in, param, who);
        else if (c == "logic_compare") {
            if (in == "setvalue" || in == "setvaluecompare") s.value = v;
            if (in == "setcomparevalue") SetKey(i, "comparevalue", param);
            if (in == "compare" || in == "setvaluecompare") Compare(i, who);
        } else if (c == "math_remap" && in == "invalue") {
            const Entity& e = ents[i];
            const float a = e.Num("in1"), b = e.Num("in2", 1), x = std::clamp(v, std::min(a, b), std::max(a, b));
            if (s.on && b != a)
                Fire(i, "outvalue", who, 0,
                     Str(e.Num("out1") + (x - a) / (b - a) * (e.Num("out2", 1) - e.Num("out1"))));
        } else if (c.starts_with("filter_") && in == "testactivator")
            Fire(i, Filter(i, who) ? "onpass" : "onfail", who);
        else if (c == "point_template" && in == "forcespawn")
            Make(i, nullptr, i);
        else if (c == "env_entity_maker" && in.starts_with("forcespawn")) {
            Pose at = Where(i);
            if (in == "forcespawnatentityorigin")
                if (const auto w = Find(Low(param), i, who); !w.empty()) at = Where(w[0]);
            const int t = First(Low(ents[i].Get("entitytemplate")), i);
            const bool ok = t >= 0 && Make(t, &at, t);
            Fire(i, ok ? "onentityspawned" : "onentityfailedspawn", i);
        } else if (c == "path_track") {
            if (in.ends_with("alternatepath")) s.ran = in[0] == 't' ? !s.ran : in[0] == 'e';
            if (in == "togglepath") s.on = !s.on;
        } else if (c == "ambient_generic")
            Tune(i, in, v, number);
        else if (c == "point_teleport" && in == "teleport") {
            for (int k : Find(Low(ents[i].Get("target")), i, who)) {
                const Pose at = Where(i);
                if (k <= kPlayer)
                    act({.what = Act::Teleport, .who = Num(k), .at = at.t, .a = ToAngles(at).yaw});
                else if (st[k].alive)
                    Move(k, i, -1, false, -1);
            }
        } else if (c == "player_speedmod" && in == "modifyspeed") {
            if (number) bodies[Num(std::min(who, kPlayer))].speed = std::clamp(v, 0.f, 10.f);
        } else if (c == "game_ui") {
            Body& b = bodies[Num(std::min(who, kPlayer))];
            if (in == "activate" && b.ui < 0) {
                b.ui = i;
                b.was = b.p.keys;
                if (s.flags & 32) act({.what = Act::Freeze, .who = Num(std::min(who, kPlayer)), .a = 1});
                Fire(i, "playeron", who);
            } else if (in == "deactivate")
                for (size_t k = 0; k < bodies.size(); ++k)
                    if (bodies[k].ui == i) {
                        bodies[k].ui = -1;
                        if (s.flags & 32) act({.what = Act::Freeze, .who = int(k), .a = 0});
                        Fire(i, "playeroff", Who(int(k)));
                    }
        } else if (c == "nmrih_objective_boundary") {
            if (in.starts_with("objectivecomplete")) {
                if (current_ && Match(current_->boundary, ents[i].name))
                    Finish(in == "objectivecompletetriggerextraction" ? Low(param) : "");
                else if (caller_ >= 0 && Spent(caller_))
                    early_.insert(ents[i].name);  // won't fire twice, the original softlocks here
            } else if (in == "objectivefail" && current_ && Match(current_->boundary, ents[i].name))
                Fail("Mission failed.");
        } else if (c == "nmrih_extract_point" && in == "start")
            Extract(i);
        else if (c == "nmrih_game_state")
            Rules(in, param, i, who);
        else if (c == "overlord_zombie_helper") {
            if (in.starts_with("inputspawn")) Swarm(-1, std::atoi(param.c_str()), in == "inputspawnignorevisibility");
            if (in == "enablespawning" || in == "disablespawning") s.on = in[0] == 'e';
        } else if (c == "game_zone_player" && in == "countplayersinzone") {
            int yes = 0, no = 0;
            for (size_t k = 0; k < bodies.size(); ++k) {
                if (!bodies[k].p.alive) continue;
                const bool is = Inside(i, Low3(bodies[k]), High3(bodies[k]));
                ++(is ? yes : no);
                Fire(i, is ? "onplayerinzone" : "onplayeroutzone", Who(int(k)));
            }
            Fire(i, "playersincount", who, 0, std::to_string(yes));
            Fire(i, "playersoutcount", who, 0, std::to_string(no));
        } else
            Show(i, in, param, v, number, who);
    }

    int Whom(const std::string& t, int self, int who) const {
        const auto v = Find(Low(t), self, who);
        return v.empty() ? who : v[0];
    }

    F3 Look3(int i) const {
        if (const int t = First(Low(ents[i].Get("target")), i); t >= 0) return Norm(Middle(t) - Where(i).t);
        return Where(i).r[0];
    }

    void Choose(int i, const std::string& in, const std::string& param, int who) {  // logic_case
        State& s = st[i];
        if (in == "invalue") {
            for (int k = 1; k <= 16; ++k) {
                char o[16];
                snprintf(o, 16, "case%02d", k);
                if (const auto cv = ents[i].Get(o); !cv.empty() && Low(cv) == Low(param)) {
                    Case(i, k, who);
                    return;
                }
            }
            Fire(i, "ondefault", who, 0, param);
            return;
        }
        std::vector<int> all;
        for (int k = 1; k <= 16; ++k) {
            char o[16];
            snprintf(o, 16, "oncase%02d", k);
            if (Has(i, o)) all.push_back(k);
        }
        if (all.empty()) return;
        if (in == "pickrandom")
            Case(i, all[Random(int(all.size()))], who);
        else if (in == "pickrandomshuffle") {
            if (s.bag.empty()) {
                s.bag = all;
                std::shuffle(s.bag.begin(), s.bag.end(), rng_);
            }
            const int pick = s.bag.back();
            s.bag.pop_back();
            Case(i, pick, who);
        }
    }

    void Tune(int i, const std::string& in, float v, bool number) {  // ambient_generic
        State& s = st[i];
        if (in == "playsound" || in == "fadein")
            Noise(i, true);
        else if (in == "stopsound" || in == "fadeout")
            Noise(i, false);
        else if (in == "togglesound")
            Noise(i, !s.ran);
        else if (in == "volume" && number) {
            if (v <= 0)
                Noise(i, false);
            else {
                s.value = std::min(v, 10.f);
                if (s.ran) Noise(i, true);
            }
        }
    }

    // nmrih_game_state
    void Rules(const std::string& in, const std::string& param, int i, int who) {
        if (in == "restartround") {
            if (restartAt_ <= 0) restartAt_ = now + 3;
        } else if (in == "endround")
            Fail("Mission failed.");
        else if (in == "extractallplayers" || in == "extractplayer")
            Win();
        else if (in == "freezeallplayers" || in == "unfreezeallplayers")
            act({.what = Act::Freeze, .a = in[0] == 'f' ? 1.f : 0.f});
        else if (in == "freezeallnpcs" || in == "unfreezeallnpcs")
            act({.what = Act::FreezeNpcs, .a = in[0] == 'f' ? 1.f : 0.f});
        else if (in == "nukeplayers")
            for (size_t k = 0; k < bodies.size(); ++k) Harm(int(k), 1000, 64);
        (void)param, (void)i, (void)who;
    }

    void Show(int i, const std::string& in, const std::string& param, float v, bool number, int who) {
        const Entity& e = ents[i];
        const State& s = st[i];
        const std::string& c = e.cls;
        if ((c == "game_text" && in == "display") || (c == "env_instructor_hint" && in == "showhint") ||
            (c == "env_hudhint" && in == "showhudhint") || (c == "point_message" && in == "display"))
            Speak(i, who);
        else if (c == "env_instructor_hint" && in == "endhint")
            act({.what = Act::Text, .name = "hint"});
        else if (c == "game_text" && in == "settext")
            SetKey(i, "message", param);
        else if (c == "env_fade" && in == "fade") {
            float col[3]{};
            Numbers(e.Get("rendercolor"), col, 3);
            const float a = e.Num("renderamt", 255) / 255;
            const bool from = s.flags & 1;
            act({.what = Act::Fade,
                 .who = (s.flags & 4) && who <= kPlayer ? Num(who) : -1,
                 .v = {col[0] / 255, col[1] / 255, col[2] / 255},
                 .a = from ? a : 0,
                 .b = from ? 0 : a,
                 .c = std::max(0.01f, e.Num("duration", 2)),
                 .d = s.flags & 8 ? -1.f : e.Num("holdtime")});
            Fire(i, "onbeginfade", who);
        } else if (c == "env_shake" && in == "startshake") {
            const float r = e.Num("radius", 500);
            const F3 at = Where(i).t;
            for (size_t k = 0; k < bodies.size(); ++k)
                if (float d = Len(bodies[k].p.feet - at); bodies[k].p.alive && ((s.flags & 1) || d < r))
                    act({.what = Act::Shake,
                         .who = int(k),
                         .a = std::clamp(e.Num("amplitude", 4) / 16, 0.05f, 1.f) * (s.flags & 1 ? 1 : 1 - d / r),
                         .b = std::clamp(e.Num("duration", 1), 0.1f, 20.f)});
        } else if (c == "env_explosion" && in == "explode") {
            const float d = e.Num("imagnitude", 100), r = e.Num("iradiusoverride");
            const F3 at = Where(i).t;
            const bool again = s.flags & 2;
            if (s.flags & 1)
                act({.what = Act::Explode, .at = at, .a = 0, .b = r > 0 ? r : d * 2.5f});
            else
                Blast(at, d, r, who);
            if (!again) Remove(i, false);
        } else if (c == "point_hurt" && in == "hurt") {
            const float d = e.Num("damage", 5), r = e.Num("damageradius", 256);
            const auto t = Low(e.Get("damagetarget"));
            if (!t.empty()) {
                for (int k : Find(t, i, who)) k <= kPlayer ? Harm(Num(k), d, 0) : Hurt(k, d, who, 0);
                return;
            }
            const F3 at = Where(i).t;
            for (size_t k = 0; k < bodies.size(); ++k)
                if (Len(bodies[k].p.feet - at) < r) Harm(int(k), d, int(e.Num("damagetype")));
        } else if (c == "phys_thruster" && in == "activate") {
            const int t = First(Low(e.Get("attach1")), i);
            float a[3]{};
            Numbers(e.Get("angles"), a, 3);
            if (t >= 0) Loose(t, Axes({a[0], a[1], a[2]})[0] * std::min(500.f, e.Num("force") * 0.1f));
        } else if (c == "env_physexplosion" && in == "explode") {
            const F3 at = Where(i).t;
            const float r = std::max(64.f, e.Num("radius", 256));
            const auto only = Low(e.Get("targetentityname"));
            for (size_t k = 0; k < st.size(); ++k)
                if (st[k].alive && st[k].kind == Prop && ents[k].part >= 0 && Len(Middle(int(k)) - at) < r &&
                    (only.empty() || only == Low(ents[k].name)))
                    Loose(int(k), Norm(Middle(int(k)) - at) * std::min(400.f, e.Num("magnitude", 100)));
        } else if (c == "player_weaponstrip" && in.starts_with("strip"))
            act({.what = Act::Strip, .who = who <= kPlayer ? Num(who) : 0});
        else if (c == "random_spawner" && in == "inputspawn")
            Roll(i);
        (void)v, (void)number;
    }

    const Scene& S;
    std::optional<Nmo> nmo_;
    std::mt19937 rng_;
    std::multimap<std::string, int> byName_, byClass_;
    std::multimap<double, Event> queue_;
    std::set<std::string> early_, tied_;  // tied_: hangs on a rope or hinge
    int caller_ = -1;
    std::map<std::pair<int, int>, int> fired_;
    std::vector<int> route_, copyOf_;
    int end_ = 0, step_ = 0, groups_ = 0, point_ = -1;
    const Objective* current_ = nullptr;
    bool done_ = false, extracting_ = false, lost_ = false;
    double restartAt_ = 0, leaveAt_ = 0;
    int shownLeft_ = -1, blasts_ = 0;
    bool waves_ = false;
    struct Owed {
        int area, left;
        bool blind;
    };
    std::deque<Owed> owed_;
    double hatch_ = 0;
    std::vector<int> loose_;
    mutable int filters_ = 0;
};
}
