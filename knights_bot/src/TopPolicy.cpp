#include "TopPolicy.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace bot {

    namespace {

        constexpr int Dx[4] = {0, 1, 0, -1};    // North, East, South, West
        constexpr int Dy[4] = {-1, 0, 1, 0};

        int clampi(int v, int lo, int hi) { return std::max(lo, std::min(hi, v)); }

        // Куда нужно уходить от сужения поля, в системе взгляда бойца:
        // 0 - не нужно, 1 - вперёд, 2 - вправо, 3 - назад, 4 - влево.
        // Смотрим на поле после ближайшего сужения (сужение каждые 5 ходов).
        int zoneFeature(int turn, int bmin, int bmax, int x, int y, int dir) {
            const int nextShrink = (turn / 5 + 1) * 5;
            const int lo = (nextShrink - turn <= 3) ? bmin + 1 : bmin;
            const int hi = (nextShrink - turn <= 3) ? bmax - 1 : bmax;
            if (lo > hi) return 0;
            const int ex = x < lo ? lo - x : (x > hi ? hi - x : 0);
            const int ey = y < lo ? lo - y : (y > hi ? hi - y : 0);
            if (ex == 0 && ey == 0) return 0;
            // Основная ось выхода, переводим в систему взгляда.
            const int wx = std::abs(ex) >= std::abs(ey) ? (ex > 0 ? 1 : -1) : 0;
            const int wy = wx == 0 ? (ey > 0 ? 1 : -1) : 0;
            const int fwd = wx * Dx[dir] + wy * Dy[dir];
            const int right = wx * (-Dy[dir]) + wy * Dx[dir];
            if (fwd > 0) return 1;
            if (right > 0) return 2;
            if (fwd < 0) return 3;
            return 4;
        }

    } // namespace

    std::array<std::uint64_t, TopPolicy::Levels> TopPolicy::keys(int turn, int bmin, int bmax, int x, int y, int dir,
                                                                 int weapon, int offhand, int ox, int oy, int odir,
                                                                 int ohp, int hp) {
        // Соперник в системе взгляда бойца: fwd - сколько клеток вперёд, right - вправо.
        const int dx = ox - x, dy = oy - y;
        const int fwd = dx * Dx[dir] + dy * Dy[dir];
        const int right = dx * (-Dy[dir]) + dy * Dx[dir];
        const int orel = (odir - dir + 4) % 4;             // куда смотрит соперник относительно нас
        const int zone = zoneFeature(turn, bmin, bmax, x, y, dir);
        const int hpd = clampi(hp - ohp, -1, 1) + 1;
        auto pack = [](std::initializer_list<int> v) {
            std::uint64_t k = 1469598103934665603ULL;
            for (int a : v) k = (k ^ static_cast<std::uint64_t>(a + 64)) * 1099511628211ULL;
            return k;
        };
        const int f6 = clampi(fwd, -6, 6), r6 = clampi(right, -6, 6);
        const int f3 = clampi(fwd, -3, 3), r3 = clampi(right, -3, 3);
        return {
            pack({0, f6, r6, orel, weapon, offhand, zone, hpd}),
            pack({1, f6, r6, orel, weapon, zone}),
            pack({2, f3, r3, weapon, zone}),
            pack({3, weapon, zone, std::abs(fwd) + std::abs(right) <= 4 ? 1 : 0}),
        };
    }

    // v: turn bmin bmax x y dir hp weapon offhand ox oy odir ohp oweapon ooffhand buffered action
    void TopPolicy::add(const std::array<int, 17>& v, float weight) {
        const int a = v[16];
        if (a < 0 || a > 5 || v[5] < 0 || v[5] > 3 || v[11] < 0 || v[11] > 3) return;
        const auto k = keys(v[0], v[1], v[2], v[3], v[4], v[5], v[7], v[8], v[9], v[10], v[11], v[12], v[6]);
        for (int l = 0; l < Levels; ++l) _tables[l][k[l]][a] += weight;
        _all[a] += weight;
        ++_samples;
    }

    bool TopPolicy::load(const std::string& path) {
        std::ifstream in(path);
        if (!in) return false;
        std::string line;
        while (std::getline(in, line)) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream ss(line);
            std::array<int, 17> v{};
            bool ok = true;
            for (int& x : v) ok = ok && static_cast<bool>(ss >> x);
            if (!ok) continue;
            std::string name;
            ss >> name;                                  // 18-я колонка - имя игрока (может отсутствовать)
            add(v, weightOf(name));
        }
        return _samples > 0;
    }

    int TopPolicy::learnFromHistory(const nlohmann::json& frames, const std::function<bool(const std::string&)>& isStrong,
                                    std::ostream* out) {
        if (!frames.is_array() || frames.size() < 2) return 0;
        auto dirOf = [](const std::string& s) {
            return s == "North" ? 0 : s == "East" ? 1 : s == "South" ? 2 : s == "West" ? 3 : -1;
        };
        auto weaponOf = [](const std::string& s) { return s == "Sword" ? 0 : s == "Spear" ? 1 : s == "Bow" ? 2 : -1; };
        auto offOf = [](const std::string& s) {
            return s == "Shield" ? 0 : s == "Hammer" ? 1 : s == "GrapplingHook" ? 2 : -1;
        };
        auto actOf = [](const std::string& s) {
            return s == "Move" ? 0 : s == "TurnLeft" ? 1 : s == "TurnRight" ? 2 : s == "HitMain" ? 3
                 : s == "HitOffhand" ? 4 : s == "Wait" ? 5 : -1;
        };
        int added = 0;
        try {
            for (size_t i = 1; i < frames.size(); ++i) {
                const auto& prev = frames[i - 1].at("state");
                const auto& f1 = prev.at("fighter1");
                const auto& f2 = prev.at("fighter2");
                for (const auto& e : frames[i].at("events")) {
                    if (e.value("eventType", "") != "ActionPopped") continue;
                    const std::string d = e.value("description", "");
                    const auto pos = d.find(" performed ");
                    if (pos == std::string::npos) continue;
                    const std::string who = d.substr(0, pos);
                    const int a = actOf(d.substr(pos + 11));
                    if (a < 0 || !isStrong(who)) continue;
                    const bool first = f1.value("name", "") == who;
                    if (!first && f2.value("name", "") != who) continue;
                    const auto& me = first ? f1 : f2;
                    const auto& op = first ? f2 : f1;
                    if (!me.value("isAlive", false) || !op.value("isAlive", false)) continue;
                    const std::array<int, 17> v{
                        frames[i - 1].value("turnNumber", prev.value("turnNumber", 0)),
                        prev.at("boundsMin").value("x", 0), prev.at("boundsMax").value("x", 19),
                        me.at("position").value("x", 0), me.at("position").value("y", 0),
                        dirOf(me.value("direction", "")), me.value("hitPoints", 0),
                        weaponOf(me.value("mainWeapon", "")), offOf(me.value("offhandItem", "")),
                        op.at("position").value("x", 0), op.at("position").value("y", 0),
                        dirOf(op.value("direction", "")), op.value("hitPoints", 0),
                        weaponOf(op.value("mainWeapon", "")), offOf(op.value("offhandItem", "")),
                        me.value("bufferedMovesCount", 0), a};
                    if (v[7] < 0 || v[8] < 0 || v[13] < 0 || v[14] < 0) continue;
                    add(v, weightOf(who));
                    ++added;
                    if (out) {
                        for (int x : v) *out << x << ' ';
                        *out << who << '\n';
                    }
                }
            }
        } catch (const nlohmann::json::exception&) {
            // Неполная история - берём то, что успели разобрать.
        }
        return added;
    }

    std::array<double, 6> TopPolicy::weights(const Game& g, int who) const {
        const Fighter& me = g.f[who];
        const Fighter& op = g.f[1 - who];
        const auto k = keys(g.turn, g.boundsMin.x, g.boundsMax.x, me.pos.x, me.pos.y, static_cast<int>(me.dir),
                            static_cast<int>(me.weapon) % 3, static_cast<int>(me.offhand) % 3, op.pos.x, op.pos.y,
                            static_cast<int>(op.dir), op.hp, me.hp);
        // Сглаживание от грубого уровня к точному: каждый уровень - априорное
        // распределение для следующего (вес априорного - 4 наблюдения).
        std::array<double, 6> p{};
        double total = 0;
        for (float c : _all) total += c;
        for (int i = 0; i < 6; ++i) p[i] = total > 0 ? _all[i] / total : 1.0 / 6;
        for (int l = Levels - 1; l >= 0; --l) {
            const auto it = _tables[l].find(k[l]);
            if (it == _tables[l].end()) continue;
            double n = 0;
            for (float c : it->second) n += c;
            constexpr double prior = 4.0;
            for (int i = 0; i < 6; ++i) p[i] = (it->second[i] + prior * p[i]) / (n + prior);
        }
        return p;
    }

} // namespace bot
