// nmrih objective files, their texts, and rigid transforms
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
        num(INT_MAX);
        const auto name = text();
        std::vector<std::string> e;
        for (int k = num(5000); k--;) e.push_back(Low(text()));
        for (auto& s : n.steps)
            if (s.name == name) s.anti.insert(s.anti.end(), e.begin(), e.end());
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
