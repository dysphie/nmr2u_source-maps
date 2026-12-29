// Runs a map's entities: outputs and inputs, triggers, doors, buttons, items, trains, and the objectives of an .nmo
// file. No engine calls.
#pragma once
#include <chrono>
#include <random>
#include "world.h"

namespace src {
// ---- .nmo ----------------------------------------------------------------------------------------
struct Objective {
    int id = 0;
    std::string name, text, boundary;
    std::vector<std::string> ents, anti;
    std::vector<int> next;
};

struct Nmo {
    std::vector<Objective> steps;
    std::map<int, std::string> extractions;

    const Objective* Find(int id) const {
        for (auto& s : steps)
            if (s.id == id) return &s;
        return nullptr;
    }
};

inline Nmo LoadNmo(const Bytes& b) {
    const View v(b);
    size_t o = 1;
    Nmo n;
    if (v.n < 17 || v.p[0] != 'v' || v.at<int32_t>(1) != 1) throw Error("not an NMRiH objective file");
    o = 5;
    auto num = [&](int most) {
        const int i = v.at<int32_t>(o);
        o += 4;
        if (i < 0 || i > most) throw Error("objective file is damaged");
        return i;
    };
    auto text = [&] {
        std::string s = v.str(o, 4096);
        o += s.size() + 1;
        return s;
    };
    const int steps = num(1000), anti = num(1000), ends = num(1000);
    for (int i = 0; i < steps; ++i) {
        Objective s;
        s.id = num(INT_MAX);
        s.name = text();
        s.text = Low(text());
        if (!s.text.empty() && s.text[0] == '#') s.text.erase(0, 1);
        s.boundary = Low(text());
        for (int k = num(5000); k--;) s.ents.push_back(Low(text()));
        for (int k = num(1000); k--;) s.next.push_back(num(INT_MAX));
        n.steps.push_back(std::move(s));
    }
    for (int i = 0; i < anti; ++i) {
        const int id = num(INT_MAX);
        text();
        std::vector<std::string> e;
        for (int k = num(5000); k--;) e.push_back(Low(text()));
        for (auto& s : n.steps)
            if (s.id == id) s.anti = e;
    }
    for (int i = 0; i < ends; ++i) {
        const int id = num(INT_MAX);
        n.extractions[id] = Low(text());
    }
    return n;
}

// ---- rigid transforms ----------------------------------------------------------------------------
struct Pose {
    std::array<F3, 3> r{F3{1, 0, 0}, F3{0, 1, 0}, F3{0, 0, 1}};
    F3 t;
};

inline F3 operator*(const Pose& p, F3 v) { return Turn(p.r, v) + p.t; }

inline Pose operator*(const Pose& a, const Pose& b) {
    return {{Turn(a.r, b.r[0]), Turn(a.r, b.r[1]), Turn(a.r, b.r[2])}, a * b.t};
}

inline Pose Inverse(const Pose& p) {
    Pose q;
    q.r = {F3{p.r[0].x, p.r[1].x, p.r[2].x}, F3{p.r[0].y, p.r[1].y, p.r[2].y}, F3{p.r[0].z, p.r[1].z, p.r[2].z}};
    q.t = Turn(q.r, p.t) * -1;
    return q;
}

inline Angles3 ToAngles(const Pose& p) {
    const float d = 57.29578f;
    const F3 f = p.r[0];
    return {std::atan2(-f.z, std::hypot(f.x, f.y)) * d, std::atan2(f.y, f.x) * d, std::atan2(p.r[1].z, p.r[2].z) * d};
}

struct Player {
    F3 feet, eye, look;
    bool use = false, useHeld = false, attack = false;
    float reach = 100, damage = 25;
};  // use/attack: pressed since the last call

class Game {
public:
    struct State {
        bool alive = true, on = true, locked = false, shown = true, solid = true, touching = false, dirty = false,
             carried = false, ran = false;
        int door = 0;
        float open = 0, sign = 1, health = 0, value = 0, speed = 0, held = 0;
        double next = 0;
        Pose rest, local;
        int parent = -1, track = -1;
        std::vector<int> bag;
    };

    // Supplied by the owner.
    std::function<void(const std::string&)> say = [](auto&) {};
    std::function<void(F3, float)> teleport = [](F3, float) {};
    std::function<void(int, bool)> hit = [](int, bool) {};  // entity, broken
    std::map<std::string, std::string> words;               // lower-case keys
    std::vector<State> st;
    double now = 0;

    Game(const Scene& s, std::optional<Nmo> nmo, uint32_t seed) : S(s), nmo_(std::move(nmo)), rng_(seed) {}

    void Start() {
        st.assign(S.entities.size(), {});
        byName_.clear();
        queue_.clear();
        extra_.assign(S.entities.size(), {});
        current_ = nullptr;
        done_ = false;
        carrying_ = -1;
        extracting_ = false;
        route_.clear();
        fired_.clear();
        step_ = 0;
        end_ = 0;
        aim_ = -1;
        now = 0;
        for (size_t i = 0; i < st.size(); ++i) {
            const Entity& e = S.entities[i];
            State& s = st[i];
            if (!e.name.empty()) byName_.emplace(e.name, int(i));
            const int f = Flags(int(i));
            const std::string& c = e.cls;
            s.rest.t = e.origin;
            if (!e.brush) s.rest.r = Axes(e.angles);
            s.health = e.health;
            s.value = e.Num(c == "math_counter" ? "startvalue" : "initialvalue");
            s.speed = 0;
            s.on = !(e.Num("startdisabled") != 0 ||
                     (c.starts_with("trigger_progress") || c == "trigger_keypad" ? f & 1 : 0));
            if (c == "func_brush" && !s.on) s.shown = s.solid = false;
            if (c == "func_brush" && e.Num("solidity") == 1) s.solid = false;
            if (c == "func_illusionary") s.solid = false;
            s.locked = (IsDoor(c) || IsButton(c)) && (f & 2048);
            if (c == "func_tracktrain" || c == "func_tanktrain") s.track = -2;
            if ((c == "prop_door_rotating" && e.Num("spawnpos") > 0) ||
                (c.starts_with("func_door") && ((f & 1) || e.Num("spawnpos") == 1))) {
                s.door = 2;
                s.open = 1;
            }
        }
        for (size_t i = 0; i < st.size(); ++i)
            if (const auto p = Low(S.entities[i].Get("parentname")); !p.empty()) {
                const auto it = byName_.find(p.substr(0, p.find(',')));
                if (it != byName_.end() && it->second != int(i)) st[i].parent = it->second;
            }
        // Things a template spawns later do not exist yet.
        for (size_t i = 0; i < st.size(); ++i)
            if (S.entities[i].cls == "point_template" && !(Flags(int(i)) & 1))
                for (int t : Templated(int(i))) st[t].alive = false;
        // Pick the way through the objectives and drop what belongs to the others.
        if (nmo_ && !nmo_->steps.empty()) {
            const Objective* o = &nmo_->steps[0];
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
            auto drop = [&](const std::vector<std::string>& names) {
                for (auto& n : names) Each(n, -1, -1, [&](int i) { st[i].alive = false; });
            };
            std::set<std::string> keep;
            for (auto& s : nmo_->steps)
                if (OnRoute(s.id)) keep.insert(s.ents.begin(), s.ents.end());
            for (auto& s : nmo_->steps) {
                if (OnRoute(s.id))
                    drop(s.anti);
                else
                    for (auto& n : s.ents)
                        if (!keep.count(n)) drop({n});
            }
        }
        for (size_t i = 0; i < st.size(); ++i) {
            const auto& c = S.entities[i].cls;
            st[i].dirty = true;
            if (c == "logic_auto")
                for (auto* k : {"onmapspawn", "onnewgame", "onmultinewround", "onmultinewmap", "onmaptransition"})
                    Fire(int(i), k, kPlayer);
            if (c == "logic_relay") Fire(int(i), "onspawn", kPlayer);
            if (c == "logic_timer") st[i].next = Wait(int(i));
            if (c == "nmrih_game_state") Fire(int(i), "onroundrestart", kPlayer);
            if ((c == "func_tracktrain" || c == "func_tanktrain") && S.entities[i].Num("startspeed") > 0 &&
                !(Flags(int(i)) & 1) && !S.entities[i].name.empty()) {
                st[i].speed = 0;
            }
        }
        if (!route_.empty()) Begin(route_[0]);
    }

    void Tick(double dt, const Player& p) {
        dt = std::clamp(dt, 0.0, 0.1);
        now += dt;
        player_ = p;
        const auto began = std::chrono::steady_clock::now();
        for (int guard = 0; !queue_.empty() && queue_.begin()->first <= now && guard < 3000; ++guard) {
            if (guard % 64 == 63 && std::chrono::steady_clock::now() - began > std::chrono::milliseconds(50)) break;
            const Event e = queue_.begin()->second;
            queue_.erase(queue_.begin());
            Deliver(e);
        }
        for (size_t i = 0; i < st.size(); ++i) {
            State& s = st[i];
            if (!s.alive) continue;
            const Entity& e = S.entities[i];
            const std::string& c = e.cls;
            const int id = int(i);
            if (IsDoor(c))
                MoveDoor(id, dt);
            else if (c.starts_with("func_t") && s.track != -1)
                MoveTrain(id, dt);
            else if (c == "logic_timer") {
                if (s.on && now >= s.next) {
                    s.next = now + Wait(id);
                    Fire(id, "ontimer", kPlayer);
                }
            } else if (IsTouch(c) && e.part >= 0)
                Touch(id);
        }
        if (carrying_ >= 0) {
            State& s = st[carrying_];
            if (!s.alive)
                carrying_ = -1;
            else {
                const F3 f = Norm({p.look.x, p.look.y, 0});
                s.local = {};
                s.rest.t = p.eye + p.look * 26 + F3{f.y, -f.x, 0} * 14 + F3{0, 0, -14};
                s.rest.r = Axes({0, std::atan2(f.y, f.x) * 57.29578f, 0});
                s.dirty = true;
            }
        }
        aim_ = Aim(p);
        Use(p, dt);
        if (p.attack)
            if (const int t =
                    Ray(p, p.reach,
                        [&](int i) { return Breakable(i) || (IsButton(S.entities[i].cls) && (Flags(i) & 512)); });
                t >= 0)
                Damage(t, p.damage);
        for (size_t i = 0; i < st.size(); ++i)
            if (S.entities[i].cls == "func_breakable" && (Flags(int(i)) & 4) && Breakable(int(i)) &&
                Inside(int(i), p.feet - F3{14, 14, 3}, p.feet + F3{14, 14, 1}))
                Break(int(i));  // gives way when stood on
        for (int depth = 0; depth < 8; ++depth) {
            bool more = false;
            for (State& c : st)
                if (!c.dirty && c.parent >= 0 && st[c.parent].dirty) c.dirty = more = true;
            if (!more) break;
        }
    }

    // ---- what the owner draws
    Pose Where(int i, int depth = 0) const {
        const State& s = st[i];
        const Pose own = s.rest * s.local;
        if (s.parent < 0 || depth > 8 || s.carried) return own;
        return Where(s.parent, depth + 1) * Inverse(st[s.parent].rest) * own;
    }

    // The player can break it, now or after more hits.
    bool Breakable(int i) const {
        const Entity& e = S.entities[i];
        const State& s = st[i];
        if (e.part < 0 || !s.alive || !s.shown || s.carried) return false;
        if (e.cls.starts_with("func_breakable")) return true;
        return s.health > 0 &&
               (e.cls == "func_physbox" || e.cls.starts_with("prop_physics") || e.cls.starts_with("prop_dynamic"));
    }

    bool Visible(int i) const {
        const State& s = st[i];
        return s.alive && s.shown;
    }

    bool SolidNow(int i) const {
        const State& s = st[i];
        return s.alive && s.shown && s.solid && !s.carried &&
               !(S.entities[i].cls.starts_with("prop_physics") && Pickable(i));
    }

    std::string Prompt() const {  // what E would do
        if (aim_ < 0) return carrying_ >= 0 ? "E  Put down " + Label(carrying_) : "";
        const std::string& c = S.entities[aim_].cls;
        const State& s = st[aim_];
        if (Hold(c)) {
            const float len = Length(aim_);
            return s.held > 0              ? "Hold E  " + std::to_string(int(100 * s.held / len)) + "%"
                   : c == "trigger_keypad" ? "Hold E  Enter the code"
                                           : "Hold E";
        }
        if (Pickable(aim_)) return "E  Pick up " + Label(aim_);
        if (IsDoor(c)) return s.locked ? "Locked" : s.door == 0 || s.door == 3 ? "E  Open" : "E  Close";
        return s.locked ? "Locked" : "E  Use";
    }

    std::string ObjectiveText() const {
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

    // Where to go: something the objective highlights, or the extraction zone.
    std::optional<F3> Goal() const {
        std::optional<F3> best;
        float dist = 1e9f;
        auto offer = [&](int i) {
            if (!st[i].alive || st[i].carried) return;
            const F3 c = Middle(i);
            const float d = Len(c - player_.feet);
            if (d < dist) dist = d, best = c;
        };
        if (extracting_) {
            for (size_t i = 0; i < st.size(); ++i)
                if (S.entities[i].cls == "func_nmrih_extractionzone" && st[i].on) offer(int(i));
            if (!best) Each(nmo_ && nmo_->extractions.count(end_) ? nmo_->extractions.at(end_) : "", -1, -1, offer);
            return best;
        }
        if (!current_) return best;
        Each(current_->boundary, -1, -1, [&](int b) {
            for (int k = 1; k <= 10; ++k)
                if (const auto n = Low(S.entities[b].Get(("glowentity" + std::to_string(k) + "name").c_str()));
                    !n.empty())
                    Each(n, b, -1, offer);
        });
        if (!best) Each(current_->boundary, -1, -1, offer);
        return best;
    }

    bool Complete() {
        if (extracting_) {
            Win();
            return true;
        }
        if (!current_) return false;
        const auto* was = current_;
        Each(current_->boundary, -1, -1, [&](int b) {
            Fire(b, "onobjectivecomplete", kPlayer);
            Fire(b, "onobjectiveend", kPlayer);
        });
        if (was == current_) Advance();
        return true;
    }  // also what !next does

    std::optional<std::pair<F3, float>> Spawn() {
        std::vector<int> a;
        for (size_t i = 0; i < st.size(); ++i)
            if (S.entities[i].cls == "info_player_nmrih" && !(Flags(int(i)) & 1) && st[i].on) a.push_back(int(i));
        if (a.empty())
            for (size_t i = 0; i < st.size(); ++i)
                if (S.entities[i].cls.starts_with("info_player")) a.push_back(int(i));
        if (a.empty()) return {};
        const Entity& e = S.entities[a[Random(int(a.size()))]];
        return std::pair{e.origin, e.angles.yaw};
    }

    size_t Pending() const { return queue_.size(); }

    void Input(const std::string& target, const std::string& input, const std::string& param = "") {
        Deliver({target, Low(input), param, kPlayer, -1});
    }

private:
    static constexpr int kPlayer = -2;

    struct Event {
        std::string target, input, param;
        int activator, caller;
    };

    int Flags(int i) const { return int(S.entities[i].Num("spawnflags")); }

    int Random(int n) { return n > 1 ? int(std::uniform_int_distribution<int>(0, n - 1)(rng_)) : 0; }

    static bool IsDoor(const std::string& c) {
        return c.starts_with("func_door") || c == "prop_door_rotating" || c == "func_movelinear";
    }

    static bool IsButton(const std::string& c) {
        return c == "func_button" || c == "func_rot_button" || c == "momentary_rot_button";
    }

    static bool Hold(const std::string& c) {
        return c == "trigger_progress_use" || c == "trigger_progress_weapon" || c == "trigger_keypad";
    }

    static bool IsTouch(const std::string& c) {
        return c == "trigger_once" || c == "trigger_multiple" || c == "trigger_teleport" || c == "trigger_hurt" ||
               c == "trigger_allplayer" || c == "func_nmrih_extractionzone";
    }

    bool Pickable(int i) const {
        const Entity& e = S.entities[i];
        const auto& c = e.cls;
        return e.part >= 0 &&
               (c.starts_with("tool_") || c.starts_with("item_") ||
                (c.starts_with("prop_physics") && !e.name.empty() && !(Flags(i) & 8) && Size(i) < 60)) &&
               c != "item_inventory_box";
    }

    float Size(int i) const {
        const Part& p = S.parts[S.entities[i].part];
        return Len(p.hi - p.lo);
    }

    std::string Label(int i) const {
        std::string n = S.entities[i].cls;
        if (n.starts_with("prop_")) {
            n = Low(S.entities[i].Get("model"));
            n = n.substr(n.rfind('/') + 1);
            n = n.substr(0, n.find('.'));
        } else
            n = n.substr(n.find('_') + 1);
        std::replace(n.begin(), n.end(), '_', ' ');
        return n;
    }

    float Length(int i) const {
        return S.entities[i].cls == "trigger_keypad" ? 1.5f
                                                     : std::clamp(S.entities[i].Num("use_length", 5), 0.1f, 60.f);
    }

    double Wait(int i) {
        const Entity& e = S.entities[i];
        if (e.Num("userandomtime")) {
            const float a = e.Num("lowerrandombound"), b = e.Num("upperrandombound", 5);
            return std::max(0.05f, a + (b - a) * Random(1000) / 999.f);
        }
        return std::max(0.05f, e.Num("refiretime", 1));
    }

    bool OnRoute(int id) const { return std::find(route_.begin(), route_.end(), id) != route_.end(); }

    std::vector<int> Templated(int t) const {
        std::vector<int> v;
        for (int k = 1; k <= 16; ++k) {
            char key[16];
            snprintf(key, 16, "template%02d", k);
            if (const auto n = Low(S.entities[t].Get(key)); !n.empty())
                Each(n, -1, -1, [&](int i) {
                    if (i != t) v.push_back(i);
                });
        }
        return v;
    }

    void Bounds(int i, F3& lo, F3& hi) const {
        const Part& p = S.parts[S.entities[i].part];
        const Pose w = Where(i);
        lo = {1e9f, 1e9f, 1e9f};
        hi = lo * -1;
        for (int k = 0; k < 8; ++k) {
            const F3 c = w * F3{k & 1 ? p.hi.x : p.lo.x, k & 2 ? p.hi.y : p.lo.y, k & 4 ? p.hi.z : p.lo.z};
            lo = {std::min(lo.x, c.x), std::min(lo.y, c.y), std::min(lo.z, c.z)};
            hi = {std::max(hi.x, c.x), std::max(hi.y, c.y), std::max(hi.z, c.z)};
        }
    }

    F3 Middle(int i) const {
        if (S.entities[i].part < 0) return Where(i).t;
        F3 a, b;
        Bounds(i, a, b);
        return (a + b) * 0.5f;
    }

    template <class F>
    int Ray(const Player& p, float reach, F ok) const {
        int best = -1;
        float bt = reach;
        for (size_t i = 0; i < st.size(); ++i) {
            if (S.entities[i].part < 0 || !st[i].alive || st[i].carried || !ok(int(i))) continue;
            F3 lo, hi;
            Bounds(int(i), lo, hi);
            float t0 = 0, t1 = bt;
            const float o[3] = {p.eye.x, p.eye.y, p.eye.z}, d[3] = {p.look.x, p.look.y, p.look.z},
                        l[3] = {lo.x - 3, lo.y - 3, lo.z - 3}, h[3] = {hi.x + 3, hi.y + 3, hi.z + 3};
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
            if (t0 <= t1 && t0 < bt) bt = t0, best = int(i);
        }
        return best;
    }

    int Aim(const Player& p) const {
        return Ray(p, 90, [&](int i) {
            const auto& c = S.entities[i].cls;
            const State& s = st[i];
            if (Hold(c)) return s.on;
            if (!s.shown) return false;
            if (IsButton(c)) return !(s.next < 0) && c != "momentary_rot_button";
            if (c == "prop_door_rotating") return true;
            if (c.starts_with("func_door")) return (Flags(i) & 256) != 0;
            return Pickable(i);
        });
    }

    void Use(const Player& p, double dt) {
        for (size_t i = 0; i < st.size(); ++i)
            if (st[i].held > 0 && !(p.useHeld && aim_ == int(i))) {
                if (!(Flags(int(i)) & 8)) st[i].held = 0;
                Fire(int(i), "onenduse", kPlayer);
                if (st[i].held > 0) st[i].held = -st[i].held;
            }
        if (aim_ >= 0 && Hold(S.entities[aim_].cls) && p.useHeld) {
            State& s = st[aim_];
            if (s.held <= 0) {
                s.held = -s.held;
                Fire(aim_, "onuse", kPlayer);
            }
            s.held += float(dt);
            if (s.held >= Length(aim_)) {
                const int id = aim_;
                s.held = 0;
                aim_ = -1;
                if (Flags(id) & (S.entities[id].cls == "trigger_keypad" ? 2 : 4))
                    s.on = false;
                else if (S.entities[id].cls != "trigger_keypad")
                    s.on = s.ran = true;
                Fire(id, "ontrigger", kPlayer);
            }
            return;
        }
        if (!p.use) return;
        if (carrying_ >= 0 && (aim_ < 0 || Pickable(aim_))) {
            State& s = st[carrying_];
            const Entity& e = S.entities[carrying_];
            const Part& part = S.parts[e.part];
            const F3 f = Norm({p.look.x, p.look.y, 0});
            s.carried = false;
            s.rest.t = p.feet + f * 30 + F3{0, 0, 2 - part.lo.z};
            s.dirty = true;
            carrying_ = -1;
            return;
        }
        if (aim_ < 0) return;
        const std::string& c = S.entities[aim_].cls;
        if (Pickable(aim_)) {
            const int id = aim_;
            const Pose w = Where(id);
            st[id].rest = w;
            st[id].local = {};
            st[id].carried = true;
            st[id].parent = -1;
            st[id].dirty = true;
            carrying_ = id;
            aim_ = -1;
            Fire(id, "onplayerpickup", kPlayer);
            Fire(id, "onplayeruse", kPlayer);
            say("Picked up: " + Label(id));
            return;
        }
        if (IsButton(c))
            Press(aim_);
        else if (IsDoor(c)) {
            if (st[aim_].locked) {
                Fire(aim_, "onlockeduse", kPlayer);
                return;
            }
            SetDoor(aim_, st[aim_].door == 0 || st[aim_].door == 3);
        }
    }

    void Press(int i) {
        State& s = st[i];
        if (s.locked) {
            Fire(i, "onuselocked", kPlayer);
            return;
        }
        if (s.next < 0 || now < s.next) return;
        const float w = S.entities[i].Num("wait", 3);
        s.next = w < 0 ? -1 : now + std::max(0.2f, w);
        Fire(i, "onpressed", kPlayer);
        Fire(i, "onin", kPlayer);
        if (w >= 0) Fire(i, "onout", kPlayer, w);
    }

    void SetDoor(int i, bool open) {
        State& s = st[i];
        if (open == (s.door == 1 || s.door == 2)) return;
        if (open) {
            const Pose w = Where(i);
            s.sign = 1;
            if (S.entities[i].cls == "prop_door_rotating") {
                const F3 to = player_.feet - w.t;
                const float along = Dot(to, w.r[0]);
                s.sign = along > 0 ? 1.f : -1.f;
                const float od = S.entities[i].Num("opendir");
                if (od == 1) s.sign = 1;
                if (od == 2) s.sign = -1;
            } else if (Flags(i) & 2)
                s.sign = -1;
        }
        s.door = open ? 1 : 3;
        Fire(i, open ? "onopen" : "onclose", kPlayer);
        if (const auto t = Low(S.entities[i].Get("slavename")); !t.empty())
            Each(t, i, -1, [&](int k) {
                if (k != i && IsDoor(S.entities[k].cls)) {
                    st[k].door = open ? 1 : 3;
                }
            });
    }

    void MoveDoor(int i, double dt) {
        State& s = st[i];
        const Entity& e = S.entities[i];
        const bool linear = e.cls == "func_door" || e.cls == "func_movelinear";
        F3 dir;
        float travel = e.Num("distance", 90);
        if (linear) {
            float a[3]{};
            Numbers(e.Get("movedir"), a, 3);
            dir = Axes({a[0], a[1], a[2]})[0];
            const Part& p = S.parts[e.part < 0 ? 0 : e.part];
            const F3 sz = p.hi - p.lo;
            travel = e.cls == "func_movelinear"
                         ? e.Num("movedistance", 100)
                         : std::abs(dir.x) * sz.x + std::abs(dir.y) * sz.y + std::abs(dir.z) * sz.z - e.Num("lip");
        }
        if (s.door == 1 || s.door == 3) {
            const float step = float(dt) * std::max(1.f, e.Num("speed", 100)) / std::max(1.f, std::abs(travel));
            s.open += s.door == 1 ? step : -step;
            if (s.open >= 1) {
                s.open = 1;
                s.door = 2;
                const float w = e.Num(e.cls == "prop_door_rotating" ? "returndelay" : "wait", -1);
                s.next = w >= 0 && !(Flags(i) & 32) && e.cls != "func_movelinear" ? now + w : -1;
                Fire(i, "onfullyopen", kPlayer);
            }
            if (s.open <= 0) {
                s.open = 0;
                s.door = 0;
                Fire(i, "onfullyclosed", kPlayer);
            }
            s.dirty = true;
        } else if (s.door == 2 && s.next > 0 && now >= s.next) {
            s.next = -1;
            SetDoor(i, false);
        }
        if (!s.dirty) return;
        s.local = {};
        if (linear)
            s.local.t = dir * (travel * s.open);
        else {
            const float a = travel * s.open * s.sign;
            const int f = e.cls == "prop_door_rotating" ? 0 : Flags(i);
            s.local.r = f & 64 ? Axes({0, 0, a}) : f & 128 ? Axes({a, 0, 0}) : Axes({0, a, 0});
        }
    }

    void MoveTrain(int i, double dt) {
        State& s = st[i];
        if (s.track == -2) {
            s.track = -1;
            Each(Low(S.entities[i].Get("target")), i, -1, [&](int k) {
                if (s.track < 0) s.track = k;
            });
            if (s.track < 0) return;
            s.rest.t = S.entities[s.track].origin + F3{0, 0, S.entities[i].Num("height", 4)};
            s.dirty = true;
        }
        if (s.speed <= 0) return;
        float left = s.speed * float(dt);
        for (int guard = 0; left > 0 && guard < 20; ++guard) {
            int next = -1;
            const std::string t = Low(S.entities[s.track].Get("target"));
            if (!t.empty())
                Each(t, s.track, -1, [&](int k) {
                    if (next < 0) next = k;
                });
            if (next < 0) {
                s.speed = 0;
                break;
            }
            const F3 to = S.entities[next].origin + F3{0, 0, S.entities[i].Num("height", 4)}, d = to - s.rest.t;
            const float len = Len(d);
            const F3 dir = Norm(d);
            if (S.entities[i].Num("orientationtype", 1) != 0 && std::hypot(d.x, d.y) > 1)
                s.rest.r = Axes({0, std::atan2(dir.y, dir.x) * 57.29578f, 0});
            if (len > left) {
                s.rest.t = s.rest.t + dir * left;
                left = 0;
            } else {
                s.rest.t = to;
                left -= len;
                s.track = next;
                Fire(next, "onpass", i);
                if (const float v = S.entities[next].Num("speed"); v > 0) s.speed = v;
            }
            s.dirty = true;
        }
    }

    bool PassFilter(int trigger, int who) const {
        const auto n = Low(S.entities[trigger].Get("filtername"));
        if (n.empty()) return true;
        bool ok = true, any = false;
        Each(n, trigger, who, [&](int f) {
            any = true;
            ok = Filter(f, who);
        });
        return !any || ok;
    }

    bool Filter(int f, int who, int depth = 0) const {
        const Entity& e = S.entities[f];
        if (!depth) filters_ = 0;
        if (++filters_ > 2000) return false;  // filters of filters add up
        bool r = false;
        const std::string want = Low(e.Get("filtername")),
                          cls = who == kPlayer ? "player"
                                : who >= 0     ? S.entities[who].cls
                                               : "",
                          name = who >= 0 ? S.entities[who].name : "";
        if (e.cls == "filter_activator_name")
            r = Match(want, name) && !name.empty();
        else if (e.cls == "filter_activator_class")
            r = Match(Low(e.Get("filterclass")), cls);
        else if (e.cls == "filter_multi" && depth < 5) {
            const bool all = e.Num("filtertype") == 0;
            r = all;
            for (auto* k : {"filter01", "filter02", "filter03", "filter04", "filter05"})
                if (const auto n = Low(e.Get(k)); !n.empty())
                    Each(n, f, who, [&](int g) {
                        const bool b = Filter(g, who, depth + 1);
                        r = all ? r && b : r || b;
                    });
        } else
            r = who == kPlayer;
        return r != (e.Get("negated") == "1" || Low(e.Get("negated")).starts_with("entities that d"));
    }

    bool Inside(int i, F3 lo, F3 hi) const {
        F3 a, b;
        Bounds(i, a, b);
        return a.x <= hi.x && b.x >= lo.x && a.y <= hi.y && b.y >= lo.y && a.z <= hi.z && b.z >= lo.z;
    }

    void Touch(int i) {
        State& s = st[i];
        const Entity& e = S.entities[i];
        if (!s.on) {
            s.touching = false;
            return;
        }
        const int f = Flags(i);
        int who = -1;
        const F3 lo = player_.feet - F3{14, 14, 0}, hi = player_.feet + F3{14, 14, 70};
        if (Inside(i, lo, hi)) {
            const bool ends = e.cls == "func_nmrih_extractionzone";
            if ((f & 1 || f & 64 || !f || ends || e.cls == "trigger_allplayer") && PassFilter(i, kPlayer))
                who = kPlayer;
            else if (carrying_ >= 0 && PassFilter(i, carrying_))
                who = carrying_;
        }
        if (who == -1 && !Low(e.Get("filtername")).empty())
            for (size_t k = 0; k < st.size() && who == -1; ++k)
                if (st[k].alive && !st[k].carried && !S.entities[k].name.empty() && S.entities[k].part >= 0 &&
                    Pickable(int(k)) && PassFilter(i, int(k)) && Inside(i, Middle(int(k)), Middle(int(k))))
                    who = int(k);
        if (who == -1) {
            if (s.touching) {
                s.touching = false;
                Fire(i, "onendtouch", kPlayer);
                Fire(i, "onendtouchall", kPlayer);
            }
            return;
        }
        if (e.cls == "func_nmrih_extractionzone") {
            if (extracting_) {
                Fire(i, "onplayerextracted", kPlayer);
                Win();
            }
            return;
        }
        if (!s.touching) {
            s.touching = true;
            Fire(i, "onstarttouch", who);
            Fire(i, "onstarttouchall", who);
            if (e.cls == "trigger_allplayer") Fire(i, "onallplayertrigger", who);
            if (e.cls == "trigger_teleport") {
                Each(Low(e.Get("target")), i, who, [&](int d) {
                    if (who == kPlayer) teleport(S.entities[d].origin, S.entities[d].angles.yaw);
                });
                return;
            }
        }
        if (e.cls == "trigger_once") {
            Fire(i, "ontrigger", who);
            s.alive = false;
        } else if (e.cls == "trigger_multiple" && now >= s.next) {
            const float w = e.Num("wait", 0.2f);
            s.next = w < 0 ? 1e18 : now + std::max(0.1f, w);
            Fire(i, "ontrigger", who);
        }
    }

    void Damage(int i, float d) {
        State& s = st[i];
        const Entity& e = S.entities[i];
        if (IsButton(e.cls)) {
            Fire(i, "ondamaged", kPlayer);
            Press(i);
            return;
        }
        Fire(i, "ontakedamage", kPlayer);
        const bool proof = e.cls.starts_with("func_breakable") && ((Flags(i) & 1) || e.Num("material") == 7);
        if (!proof) s.health -= d;
        if (!proof && s.health <= 0)
            Break(i);
        else
            hit(i, false);
    }

    void Break(int i) {
        if (!st[i].alive) return;
        if (S.entities[i].part >= 0 && st[i].shown) hit(i, true);
        Fire(i, "onbreak", kPlayer);
        st[i].alive = false;
        st[i].dirty = true;
    }

    static bool Match(const std::string& pat, const std::string& s) {
        return pat == s ||
               (!pat.empty() && pat.back() == '*' && s.compare(0, pat.size() - 1, pat, 0, pat.size() - 1) == 0);
    }

    template <class F>
    void Each(const std::string& t, int self, int activator, F f) const {
        if (t.empty()) return;
        if (t == "!self" || t == "!caller") {
            if (self >= 0) f(self);
            return;
        }
        if (t == "!activator") {
            if (activator >= 0) f(activator);
            return;
        }
        if (t[0] == '!') return;
        std::vector<int> v;
        if (t.back() == '*') {
            for (auto it = byName_.lower_bound(t.substr(0, t.size() - 1)); it != byName_.end() && Match(t, it->first);
                 ++it)
                v.push_back(it->second);
        } else {
            const auto [a, b] = byName_.equal_range(t);
            for (auto it = a; it != b; ++it) v.push_back(it->second);
            if (v.empty())
                for (size_t i = 0; i < S.entities.size(); ++i)
                    if (S.entities[i].cls == t) v.push_back(int(i));
        }
        for (int i : v) f(i);
    }

    // One output: every "target, input, parameter, delay, times" stored under that key.
    void Fire(int i, const char* output, int activator, float extraDelay = 0, const std::string& value = "") {
        auto go = [&](const std::string& k, const std::string& v, int slot) {
            if (k != output) return;
            std::array<std::string, 5> a;
            const char sep = v.find('\x1b') != v.npos ? '\x1b' : ',';
            size_t s = 0;
            for (int n = 0; n < 5; ++n) {
                const size_t e = n == 4 ? v.npos : v.find(sep, s);
                a[n] = v.substr(s, e == v.npos ? v.npos : e - s);
                if (e == v.npos) break;
                s = e + 1;
            }
            if (a[0].empty() || a[1].empty()) return;
            const int times = a[4].empty() ? -1 : atoi(a[4].c_str());
            if (times > 0) {
                int& used = fired_[{i, slot}];
                if (used >= times) return;
                ++used;
            }
            float delay = 0;
            Numbers(a[3], &delay, 1);
            if (queue_.size() < 20000)
                queue_.emplace(now + std::max(0.f, delay) + extraDelay,
                               Event{Low(a[0]), Low(a[1]), a[2].empty() ? value : a[2], activator, i});
        };
        const auto& keys = S.entities[i].keys;
        for (size_t n = 0; n < keys.size(); ++n) go(keys[n].first, keys[n].second, int(n));
        const auto more = extra_[i];
        for (size_t n = 0; n < more.size(); ++n) go(more[n].first, more[n].second, 100000 + int(n));
    }

    void Deliver(const Event& e) {
        Each(e.target, e.caller, e.activator, [&](int i) { Input(i, e.input, e.param, e.activator); });
    }

    void Input(int i, const std::string& in, const std::string& param, int who) {
        State& s = st[i];
        const Entity& e = S.entities[i];
        const std::string& c = e.cls;
        float v = 0;
        const bool number = Numbers(param, &v, 1);
        if (c == "point_template" && in == "forcespawn") {
            if (!s.alive) return;
            for (int t : Templated(i)) {
                const Pose rest = st[t].rest;
                State f;
                f.rest = rest;
                f.parent = st[t].parent;
                f.health = S.entities[t].health;
                f.on = !(S.entities[t].Num("startdisabled") != 0);
                f.locked = st[t].locked;
                f.dirty = true;
                st[t] = f;
            }
            Fire(i, "onentityspawned", who);
            return;
        }
        if (!s.alive) return;
        if (in == "kill" || in == "killhierarchy") {
            s.alive = false;
            s.dirty = true;
            if (carrying_ == i) carrying_ = -1;
            for (size_t k = 0; k < st.size(); ++k)
                if (st[k].parent == i && st[k].alive) {
                    st[k].alive = false;
                    st[k].dirty = true;
                }
            return;
        }
        if (in.starts_with("fireuser")) {
            Fire(i, ("onuser" + in.substr(8)).c_str(), who);
            return;
        }
        if (in == "addoutput") {
            const size_t sp = param.find(' ');
            if (sp == param.npos) return;
            std::string k = Low(param.substr(0, sp)), val = param.substr(sp + 1);
            std::replace(val.begin(), val.end(), ':', ',');
            if (extra_[i].size() < 64) extra_[i].push_back({k, val});
            return;
        }
        if (in == "enable" || in == "inputenable" || in == "turnon" || in == "disable" || in == "inputdisable" ||
            in == "turnoff" || in == "toggle") {
            const bool on = in == "toggle" ? !s.on : in == "enable" || in == "inputenable" || in == "turnon";
            if (on && !s.on && c == "logic_timer") s.next = now + Wait(i);
            s.on = on;
            if (c == "func_brush" || c.starts_with("prop_dynamic")) {
                if (c == "func_brush" || in != "turnon") {
                    s.shown = on;
                    s.solid = on && !(c == "func_brush" && e.Num("solidity") == 1);
                }
                s.dirty = true;
            }
            if (IsDoor(c) && in == "toggle") SetDoor(i, s.door == 0 || s.door == 3);
            return;
        }
        if (in == "lock") {
            s.locked = true;
            return;
        }
        if (in == "unlock") {
            s.locked = false;
            return;
        }
        if (IsDoor(c)) {
            if (in == "open" || in == "openawayfrom") {
                s.locked = in == "open" ? s.locked : false;
                SetDoor(i, true);
            } else if (in == "close")
                SetDoor(i, false);
            else if (in == "setposition" && number) {
                s.door = v > 0.5f ? 1 : 3;
            }
            return;
        }
        if (IsButton(c)) {
            if (in == "press" || in == "pressin") {
                const bool l = s.locked;
                s.locked = false;
                Press(i);
                s.locked = l;
            }
            return;
        }
        if (in == "break") {
            Break(i);
            return;
        }
        if (in == "disablecollision") {
            s.solid = false;
            s.dirty = true;
            return;
        }
        if (in == "enablecollision") {
            s.solid = true;
            s.dirty = true;
            return;
        }
        if (c == "logic_relay") {
            if (in == "trigger" && s.on && !(Flags(i) & 1 && s.ran)) {
                s.ran = true;
                Fire(i, "ontrigger", who);
            } else if (in == "cancelpending")
                Cancel(i);
            return;
        }
        if (c == "math_counter") {
            const float hi = e.Num("max"), lo = e.Num("min");
            if (!s.on) return;
            if (in == "add")
                s.value += v;
            else if (in == "subtract")
                s.value -= v;
            else if (in == "setvalue" || in == "setvaluenofire")
                s.value = v;
            else if (in == "multiply")
                s.value *= v;
            else
                return;
            const bool limits = hi != 0 || lo != 0;
            const float raw = s.value;
            if (limits) s.value = std::clamp(s.value, std::min(lo, hi), std::max(lo, hi));
            if (in == "setvaluenofire") return;
            char b[32];
            snprintf(b, 32, "%g", s.value);
            Fire(i, "outvalue", who, 0, b);
            if (limits && raw >= hi) {
                if (!s.touching) {
                    s.touching = true;
                    Fire(i, "onhitmax", who);
                }
            } else
                s.touching = false;
            if (limits && raw <= lo) Fire(i, "onhitmin", who);
            return;
        }
        if (c == "logic_case") {
            std::vector<int> all;
            for (int k = 1; k <= 16; ++k) {
                char o[16];
                snprintf(o, 16, "oncase%02d", k);
                if (Has(i, o)) all.push_back(k);
            }
            int pick = -1;
            if (in == "invalue") {
                for (int k = 1; k <= 16; ++k) {
                    char o[16];
                    snprintf(o, 16, "case%02d", k);
                    const auto cv = e.Get(o);
                    if (!cv.empty() && Low(cv) == Low(param)) {
                        pick = k;
                        break;
                    }
                }
                if (pick < 0) {
                    Fire(i, "ondefault", who);
                    return;
                }
            } else if (in == "pickrandom" && !all.empty())
                pick = all[Random(int(all.size()))];
            else if (in == "pickrandomshuffle" && !all.empty()) {
                if (s.bag.empty()) {
                    s.bag = all;
                    std::shuffle(s.bag.begin(), s.bag.end(), rng_);
                }
                pick = s.bag.back();
                s.bag.pop_back();
            }
            if (pick > 0) {
                char o[16];
                snprintf(o, 16, "oncase%02d", pick);
                Fire(i, o, who);
            }
            return;
        }
        if (c == "logic_branch") {
            if (in == "setvalue" || in == "setvaluetest") s.value = v;
            if (in == "togglevalue") s.value = s.value == 0;
            if (in == "test" || in.ends_with("test")) Fire(i, s.value != 0 ? "ontrue" : "onfalse", who);
            return;
        }
        if (c == "logic_compare") {
            if (in == "setvalue" || in == "setvaluecompare") s.value = v;
            if (in == "compare" || in == "setvaluecompare") {
                const float w = e.Num("comparevalue");
                Fire(i, s.value == w ? "onequalto" : "onnotequalto", who);
                if (s.value < w) Fire(i, "onlessthan", who);
                if (s.value > w) Fire(i, "ongreaterthan", who);
            }
            return;
        }
        if (c == "logic_timer") {
            if (in == "firetimer") Fire(i, "ontimer", who);
            if (in == "refiretime" || in == "resettimer") s.next = now + Wait(i);
            return;
        }
        if (c.starts_with("filter_") && in == "testactivator") {
            Fire(i, Filter(i, who) ? "onpass" : "onfail", who);
            return;
        }
        if (c == "trigger_multiple" && in == "touchtest") {
            Fire(i, s.touching ? "ontouching" : "onnottouching", who);
            return;
        }
        if (c == "func_tracktrain" || c == "func_tanktrain") {
            const float full = std::max(1.f, e.Num("speed", 100));
            if (in == "startforward" || in == "resume")
                s.speed = s.value > 0 ? s.value : full;
            else if (in == "stop")
                s.speed = 0;
            else if (in == "setspeed" && number)
                s.speed = s.value = std::clamp(v, 0.f, 5000.f) * (v <= 1 ? full : 1);
            else if (in == "setspeedreal" && number)
                s.speed = s.value = std::clamp(v, 0.f, 5000.f);
            return;
        }
        if (c == "point_teleport" && in == "teleport") {
            const auto t = Low(e.Get("target"));
            if (t == "!player" || t == "player" || (t == "!activator" && who == kPlayer))
                teleport(e.origin, e.angles.yaw);
            else
                Each(t, i, who, [&](int k) {
                    st[k].rest.t = e.origin;
                    st[k].dirty = true;
                });
            return;
        }
        if (c == "nmrih_objective_boundary") {
            if (in.starts_with("objectivecomplete")) {
                if (current_ && Match(current_->boundary, e.name)) {
                    Fire(i, "onobjectivecomplete", who);
                    Fire(i, "onobjectiveend", who);
                    Advance();
                }
                if (in == "objectivecompletetriggerextraction") Extract();
            }
            return;
        }
        if (c == "nmrih_extract_point" && in == "start") {
            Extract();
            return;
        }
        if (c == "nmrih_game_state" && in.starts_with("extract")) {
            Win();
            return;
        }
        if (c == "game_text" && in == "display") {
            if (const auto t = e.Get("message"); !t.empty()) Speak(t);
            return;
        }
        if (c == "env_instructor_hint" && in == "showhint") {
            if (const auto t = e.Get("hint_caption"); !t.empty()) Speak(t);
            return;
        }
    }

    bool Has(int i, const std::string& o) const {
        for (auto& [k, v] : S.entities[i].keys)
            if (k == o) return true;
        for (auto& [k, v] : extra_[i])
            if (k == o) return true;
        return false;
    }

    void Cancel(int caller) {
        std::erase_if(queue_, [&](auto& q) { return q.second.caller == caller; });
    }

    void Speak(const std::string& t) {
        const auto it = words.find(Low(t[0] == '#' ? t.substr(1) : t));
        std::string s = it != words.end() ? it->second : t;
        for (size_t p; (p = s.find("\\n")) != s.npos;) s.replace(p, 2, " ");
        say(s);
    }

    void Begin(int id) {
        current_ = nmo_->Find(id);
        if (!current_) return;
        say("New objective: " + ObjectiveText());
        Each(current_->boundary, -1, -1, [&](int b) { Fire(b, "onobjectivebegin", kPlayer); });
    }

    void Advance() {
        if (step_ + 1 < int(route_.size())) {
            ++step_;
            Begin(route_[step_]);
        } else {
            current_ = nullptr;
            Extract();
        }
    }

    void Extract() {
        if (extracting_ || done_) return;
        extracting_ = true;
        current_ = nullptr;
        say("Get to the extraction point!");
        for (size_t i = 0; i < st.size(); ++i)
            if (S.entities[i].cls == "func_nmrih_extractionzone") st[i].on = true;
    }

    void Win() {
        if (done_) return;
        done_ = true;
        extracting_ = false;
        say("You reached extraction.");
        for (size_t i = 0; i < st.size(); ++i)
            if (S.entities[i].cls == "nmrih_extract_point") Fire(int(i), "onallplayersextracted", kPlayer);
    }

    const Scene& S;
    std::optional<Nmo> nmo_;
    std::mt19937 rng_;
    std::multimap<std::string, int> byName_;
    std::multimap<double, Event> queue_;
    std::map<std::pair<int, int>, int> fired_;
    std::vector<std::vector<std::pair<std::string, std::string>>> extra_;
    std::vector<int> route_;
    int end_ = 0, step_ = 0;
    const Objective* current_ = nullptr;
    bool done_ = false, extracting_ = false;
    int carrying_ = -1, aim_ = -1;
    Player player_;
    mutable int filters_ = 0;
};

inline std::map<std::string, std::string> LoadWords(const Bytes& b) {
    std::map<std::string, std::string> w;
    const KV r = ParseKV(Text(b));
    std::function<void(const KV&, int)> go = [&](const KV& k, int d) {
        for (auto& c : k.kids) {
            if (!c.value.empty()) w[c.key] = c.value;
            if (d < 4) go(c, d + 1);
        }
    };
    go(r, 0);
    return w;
}
}  // namespace src
