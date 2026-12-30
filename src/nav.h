// walkable areas of a map (.nav) and ways across them. units and axes of the source engine
#pragma once
#include <queue>
#include "world.h"

namespace src {
class Nav {
public:
    struct Area {
        F3 lo, hi;             // north west and south east corner
        float ne = 0, sw = 0;  // height of the other two
        std::vector<int> to;
        bool barred = false;  // no zombie spawns

        F3 mid() const { return {(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, (lo.z + hi.z + ne + sw) / 4}; }

        float Height(float x, float y) const {
            const float u = hi.x > lo.x ? std::clamp((x - lo.x) / (hi.x - lo.x), 0.f, 1.f) : 0,
                        v = hi.y > lo.y ? std::clamp((y - lo.y) / (hi.y - lo.y), 0.f, 1.f) : 0;
            return (lo.z * (1 - u) + ne * u) * (1 - v) + (sw * (1 - u) + hi.z * u) * v;
        }
    };

    std::vector<Area> areas;

    std::vector<F3> Eyes() const {
        std::vector<F3> out;
        for (const Area& a : areas) {
            const int nx = 1 + int((a.hi.x - a.lo.x) / 100), ny = 1 + int((a.hi.y - a.lo.y) / 100);
            for (int i = 0; i < nx; ++i)
                for (int k = 0; k < ny; ++k) {
                    const float x = a.lo.x + (a.hi.x - a.lo.x) * (i + 0.5f) / nx, y = a.lo.y + (a.hi.y - a.lo.y) * (k + 0.5f) / ny;
                    out.push_back({x, y, a.Height(x, y) + 64});
                }
        }
        return out;
    }

    static Nav Load(View file) {
        const Bytes open = Unpack(file);
        const View b(open);
        size_t o = 0;
        const auto u32 = [&] { return o += 4, b.at<uint32_t>(o - 4); };
        const auto u16 = [&] { return o += 2, b.at<uint16_t>(o - 2); };
        const auto u8 = [&] { return o += 1, b.at<uint8_t>(o - 1); };
        const auto f = [&] { return o += 4, b.at<float>(o - 4); };
        const auto skip = [&](size_t n, size_t each) {
            if (n > b.n / each || o + n * each > b.n) throw std::runtime_error("damaged nav");
            o += n * each;
        };
        if (u32() != 0xfeedface) throw std::runtime_error("not a nav");
        const uint32_t v = u32();
        if (v < 9 || v > 17) throw std::runtime_error("nav version");
        if (v >= 10) u32();
        u32();
        if (v >= 14) u8();
        for (int n = u16(); n > 0; --n) skip(u16(), 1);
        if (v > 11) u8();
        const uint32_t count = u32();
        if (count > 200000) throw std::runtime_error("damaged nav");
        Nav nav;
        std::map<uint32_t, int> byId;
        std::vector<std::vector<uint32_t>> to;
        for (uint32_t a = 0; a < count; ++a) {
            Area r;
            byId[u32()] = int(a);
            r.barred = (v >= 13 ? u32() : u16()) & 2;
            for (float* p : {&r.lo.x, &r.lo.y, &r.lo.z, &r.hi.x, &r.hi.y, &r.hi.z, &r.ne, &r.sw})
                if (*p = f(); !(std::abs(*p) < 1e5f)) throw std::runtime_error("damaged nav");
            to.emplace_back();
            for (int d = 0; d < 4; ++d)
                for (uint32_t n = u32(); n > 0; --n) to.back().push_back(u32());
            skip(u8(), 17);
            if (v < 15) skip(u8(), 14);
            for (uint32_t n = u32(); n > 0; --n) {
                skip(1, 10);
                skip(u8(), 5);
            }
            if (v >= 10) skip(u16(), 17);
            u16();
            for (int d = 0; d < 2; ++d) skip(u32(), 4);
            skip(2, 4);
            if (v >= 11) skip(4, 4);
            if (v >= 16) {
                skip(u32(), 5);
                u32();
            }
            nav.areas.push_back(std::move(r));
        }
        for (size_t a = 0; a < to.size(); ++a)
            for (uint32_t id : to[a])
                if (const auto it = byId.find(id); it != byId.end()) nav.areas[a].to.push_back(it->second);
        nav.Index();
        return nav;
    }

    int At(F3 p) const {
        int best = -1;
        float dist = 200 * 200;
        for (int i : Cell(p)) {
            const Area& a = areas[i];
            const float x = std::clamp(p.x, a.lo.x, a.hi.x), y = std::clamp(p.y, a.lo.y, a.hi.y),
                        z = p.z - a.Height(x, y), up = z < -20 ? z * 4 : z;
            const float d = (p.x - x) * (p.x - x) + (p.y - y) * (p.y - y) + up * up;
            if (d < dist) dist = d, best = i;
        }
        return best;
    }

    bool Spawnable(F3 p) const {
        for (int i : Cell(p)) {
            const Area& a = areas[i];
            if (p.x < a.lo.x || p.x > a.hi.x || p.y < a.lo.y || p.y > a.hi.y || a.barred) continue;
            if (const float z = p.z - a.Height(p.x, p.y); z > -20 && z < 120) return true;
        }
        return false;
    }

    // false: no way
    bool Next(F3 from, F3 to, F3& next) {
        const int a = At(from), b = At(to);
        if (a < 0 || b < 0) return false;
        if (a == b) return next = to, true;
        const auto& way = Way(b);
        int at = a;
        if (way[at] < 0) return false;
        const int n = way[at];
        next = Through(at, n, from);
        const float dx = next.x - from.x, dy = next.y - from.y;
        if (dx * dx + dy * dy < 20 * 20) next = n == b ? to : Through(n, way[n], from);
        return true;
    }

private:
    static constexpr float kCell = 256;

    void Index() {
        for (size_t i = 0; i < areas.size(); ++i) {
            const Area& a = areas[i];
            for (int x = int(std::floor((a.lo.x - 150) / kCell)); x <= int(std::floor((a.hi.x + 150) / kCell)); ++x)
                for (int y = int(std::floor((a.lo.y - 150) / kCell)); y <= int(std::floor((a.hi.y + 150) / kCell)); ++y)
                    cells_[{x, y}].push_back(int(i));
        }
    }

    const std::vector<int>& Cell(F3 p) const {
        static const std::vector<int> none;
        const auto it = cells_.find({int(std::floor(p.x / kCell)), int(std::floor(p.y / kCell))});
        return it == cells_.end() ? none : it->second;
    }

    // the middle of the edge two areas share, away from its ends
    F3 Through(int a, int b, F3 from) const {
        const Area &p = areas[a], &q = areas[b];
        const auto shared = [](float a0, float a1, float b0, float b1, float at) {
            const float lo = std::max(a0, b0), hi = std::min(a1, b1), in = std::min(16.f, std::max(0.f, (hi - lo) / 2));
            return hi < lo ? (lo + hi) / 2 : std::clamp(at, lo + in, hi - in);
        };
        F3 r{shared(p.lo.x, p.hi.x, q.lo.x, q.hi.x, from.x), shared(p.lo.y, p.hi.y, q.lo.y, q.hi.y, from.y), 0};
        const F3 in = q.mid() - r;  // a step into it
        const float l = std::max(1.f, std::hypot(in.x, in.y)), s = std::min(12.f, l);
        r.x += in.x / l * s;
        r.y += in.y / l * s;
        r.z = q.Height(r.x, r.y);
        return r;
    }

    // kept for the last few goals
    const std::vector<int>& Way(int goal) {
        for (auto& w : ways_)
            if (w.first == goal) return w.second;
        if (back_.empty()) {
            back_.resize(areas.size());
            for (size_t i = 0; i < areas.size(); ++i)
                for (int t : areas[i].to)
                    if (areas[t].mid().z - areas[i].mid().z < 200) back_[t].push_back(int(i));
        }
        std::vector<int> next(areas.size(), -1);
        std::vector<float> cost(areas.size(), 1e30f);
        std::priority_queue<std::pair<float, int>> q;
        q.push({0, goal});
        cost[goal] = 0;
        next[goal] = goal;
        while (!q.empty()) {
            const auto [c, i] = q.top();
            q.pop();
            if (-c > cost[i]) continue;
            for (int p : back_[i])
                if (const float d = cost[i] + Len(areas[p].mid() - areas[i].mid()) + 1; d < cost[p]) {
                    cost[p] = d;
                    next[p] = i;
                    q.push({-d, p});
                }
        }
        if (ways_.size() >= 24) ways_.erase(ways_.begin());
        ways_.push_back({goal, std::move(next)});
        return ways_.back().second;
    }

    std::map<std::pair<int, int>, std::vector<int>> cells_;
    std::vector<std::vector<int>> back_;
    std::vector<std::pair<int, std::vector<int>>> ways_;
};
}
