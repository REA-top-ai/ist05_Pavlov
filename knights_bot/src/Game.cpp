#include "Game.hpp"

#include <cstdlib>

namespace bot {

    namespace {
        constexpr int sign(int v) { return (v > 0) - (v < 0); }

        // Вектор "вправо" относительно направления взгляда (для North это East).
        constexpr Vec rightOf(Dir d) { return dirVec(turnRight(d)); }

        int bonusAt(const Game& g, Vec p) {
            for (int i = 0; i < MaxBonuses; ++i)
                if (g.bonuses[i].active && g.bonuses[i].pos == p) return i;
            return -1;
        }

        void updateAlive(Game& g) {
            for (auto& fi : g.f)
                if (fi.hp <= 0) { fi.hp = 0; fi.alive = false; }
        }

        // Подбор бонуса бойцом i (правила: docs/rules.ru.md, раздел "Бонусы").
        void collect(Game& g, int i, int b) {
            Fighter& me = g.f[i];
            Fighter& op = g.f[1 - i];
            g.bonuses[b].active = false;
            switch (g.bonuses[b].kind) {
                case BonusKind::Heart:   me.hp += 1; me.maxHp += 1; break;
                case BonusKind::Horse:   me.horse = true; break;
                case BonusKind::Reverse: me.reverse = true; break;
                case BonusKind::Tp:      if (op.alive) std::swap(me.pos, op.pos); break;
                case BonusKind::Bolt:    if (op.alive) op.hp -= 1; break;
                case BonusKind::Storm:
                    for (auto& x : g.f) if (x.alive) x.hp -= 1;
                    g.stormAt = g.turn + 5;
                    break;
                case BonusKind::Ring:    me.ring = true; break;   // само отталкивание не моделируем
                case BonusKind::Unknown: break;
            }
        }

        // Сдвиг на `steps` клеток по `d`; останавливается перед краем поля и
        // перед клеткой `blocker`.
        Vec slide(Vec from, Vec d, int steps, Vec blocker) {
            Vec p = from;
            for (int k = 0; k < steps; ++k) {
                Vec n = p + d;
                if (!onBoard(n) || n == blocker) break;
                p = n;
            }
            return p;
        }

        // Молот и крюк (фаза 3, до основных атак).
        void useOffhand(Game& g, int i) {
            Fighter& me = g.f[i];
            Fighter& op = g.f[1 - i];
            const Vec d = dirVec(me.dir);
            if (me.offhand == Offhand::Hammer) {
                // Толкает бойца или бонус с соседней клетки впереди на две клетки дальше.
                const Vec front = me.pos + d;
                if (op.alive && op.pos == front) {
                    op.pos = slide(front, d, 2, me.pos);
                } else if (int b = bonusAt(g, front); b >= 0) {
                    g.bonuses[b].pos = slide(front, d, 2, op.pos);
                }
            } else if (me.offhand == Offhand::Hook) {
                // Первая цель в пределах 5 клеток впереди притягивается на 2 клетки;
                // если она попала бы на нашу клетку - оказывается на клетку позади нас.
                for (int k = 1; k <= 5; ++k) {
                    const Vec c = me.pos + d * k;
                    if (!onBoard(c)) break;
                    const bool isOp = op.alive && op.pos == c;
                    const int b = isOp ? -1 : bonusAt(g, c);
                    if (!isOp && b < 0) continue;
                    Vec land = (k - 2 <= 0) ? me.pos - d : me.pos + d * (k - 2);
                    if (!onBoard(land)) land = c;
                    if (isOp) op.pos = land; else g.bonuses[b].pos = land;
                    break;
                }
            }
        }
    } // namespace

    int attackCells(const Fighter& a, Vec enemy, std::array<Vec, 3>& out) {
        const Vec f = dirVec(a.dir);
        const Vec r = rightOf(a.dir);
        switch (a.weapon) {
            case Weapon::Sword:
                out[0] = a.pos + f; out[1] = a.pos + f + r; out[2] = a.pos + f - r;
                return 3;
            case Weapon::Spear:
                out[0] = a.pos + f; out[1] = a.pos + f * 2;
                return 2;
            case Weapon::Bow: {
                // Лук целится в ближайшего соперника по одной из 4 осей:
                // по большей разнице координат, при равенстве - по горизонтали.
                const int dx = enemy.x - a.pos.x;
                const int dy = enemy.y - a.pos.y;
                Vec axis = std::abs(dx) >= std::abs(dy) ? Vec{sign(dx), 0} : Vec{0, sign(dy)};
                if (axis == Vec{0, 0}) axis = f;
                out[0] = a.pos + axis * 3; out[1] = a.pos + axis * 4;
                return 2;
            }
            case Weapon::Unknown: break;
        }
        return 0;
    }

    bool shieldBlocks(const Fighter& defender, Vec attacker) {
        if (!defender.shield) return false;
        const Vec f = dirVec(defender.dir);
        const Vec rel = attacker - defender.pos;
        return rel.x * f.x + rel.y * f.y > 0;   // атакующий спереди от защитника
    }

    Game step(const Game& src, Act a0, Act a1) {
        Game g = src;
        g.turn = src.turn + 1;
        const std::array<Act, 2> act{a0, a1};

        // Фаза 1: сброс щитов, повороты, подъём щитов.
        for (int i = 0; i < 2; ++i) {
            Fighter& x = g.f[i];
            x.shield = false;
            if (!x.alive) continue;
            if (act[i] == Act::TurnLeft) x.dir = turnLeft(x.dir);
            if (act[i] == Act::TurnRight) x.dir = turnRight(x.dir);
            if (act[i] == Act::HitOff && x.offhand == Offhand::Shield) x.shield = true;
        }

        // Фаза 2: перемещение, подбор бонусов, отложенный Storm.
        std::array<Vec, 2> target{g.f[0].pos, g.f[1].pos};
        std::array<bool, 2> moving{false, false};
        for (int i = 0; i < 2; ++i) {
            const Fighter& x = g.f[i];
            const Fighter& o = g.f[1 - i];
            if (!x.alive || act[i] != Act::Move) continue;
            Vec d = dirVec(x.dir);
            if (x.reverse) d = d * -1;
            Vec t = x.pos + d;
            if (x.horse) {
                t = x.pos + d * 2;
                if (o.alive && o.pos == t) t = x.pos + d * 3;   // прыжок через соперника
            }
            if (!onBoard(t) || (o.alive && o.pos == t)) continue;   // клетка занята в начале хода
            target[i] = t;
            moving[i] = true;
        }
        if (moving[0] && moving[1] && target[0] == target[1]) {
            moving[0] = moving[1] = false;                          // оба в одну клетку - оба стоят
        }
        for (int i = 0; i < 2; ++i)
            if (moving[i]) g.f[i].pos = target[i];
        for (int i = 0; i < 2; ++i) {
            if (!g.f[i].alive) continue;
            if (int b = bonusAt(g, g.f[i].pos); b >= 0) collect(g, i, b);
        }
        if (g.stormAt != 0 && g.stormAt == g.turn) {
            for (auto& x : g.f) if (x.alive) x.hp -= 1;
            g.stormAt = 0;
        }
        updateAlive(g);

        // Фаза 3: предметы второй руки, затем одновременные основные атаки.
        for (int i = 0; i < 2; ++i)
            if (g.f[i].alive && act[i] == Act::HitOff) useOffhand(g, i);

        std::array<int, 2> damage{0, 0};
        for (int i = 0; i < 2; ++i) {
            const Fighter& x = g.f[i];
            const Fighter& o = g.f[1 - i];
            if (!x.alive || act[i] != Act::HitMain) continue;
            std::array<Vec, 3> cells{};
            const int n = attackCells(x, o.pos, cells);
            for (int k = 0; k < n; ++k) {
                if (o.alive && o.pos == cells[k] && !shieldBlocks(o, x.pos)) damage[1 - i] += 1;
                if (int b = bonusAt(g, cells[k]); b >= 0 && --g.bonuses[b].hp <= 0)
                    g.bonuses[b].active = false;
            }
        }
        for (int i = 0; i < 2; ++i) g.f[i].hp -= damage[i];
        updateAlive(g);

        // Фаза 4: сужение поля по расписанию и урон за его пределами.
        if (g.turn % 5 == 0) {
            g.boundsMin = g.boundsMin + Vec{1, 1};
            g.boundsMax = g.boundsMax - Vec{1, 1};
        }
        for (auto& x : g.f)
            if (x.alive && !g.inside(x.pos)) x.hp -= 1;
        for (auto& b : g.bonuses)
            if (b.active && !g.inside(b.pos) && --b.hp <= 0) b.active = false;
        updateAlive(g);
        return g;
    }

    std::string_view actName(Act a) {
        switch (a) {
            case Act::Move:      return "Move";
            case Act::TurnLeft:  return "TurnLeft";
            case Act::TurnRight: return "TurnRight";
            case Act::HitMain:   return "HitMain";
            case Act::HitOff:    return "HitOff";
            case Act::Wait:      return "Wait";
        }
        return "?";
    }

} // namespace bot
