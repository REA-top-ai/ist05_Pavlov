#include "Strategy.hpp"

#include "TopPolicy.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <limits>
#include <vector>

namespace bot {

    namespace {
        // ---------- Таблица расстояний между "позами" (клетка + направление) ----------
        //
        // На пустом поле число действий, чтобы из позы (0,0,d0) попасть в позу
        // (dx,dy,d1), зависит только от разницы координат. Считаем его один раз
        // поиском в ширину (действия: шаг вперёд, поворот налево, поворот направо).
        constexpr int R = 40;              // |dx|,|dy| <= 40 с запасом
        constexpr int W = 2 * R + 1;
        constexpr std::uint8_t Far = 99;

        struct PoseTable {
            std::vector<std::uint8_t> d = std::vector<std::uint8_t>(4 * W * W * 4, Far);
            static int idx(int d0, int dx, int dy, int d1) { return ((d0 * W + dx + R) * W + dy + R) * 4 + d1; }

            PoseTable() {
                for (int d0 = 0; d0 < 4; ++d0) {
                    std::deque<std::array<int, 3>> q;
                    d[idx(d0, 0, 0, d0)] = 0;
                    q.push_back({0, 0, d0});
                    while (!q.empty()) {
                        auto [x, y, dir] = q.front();
                        q.pop_front();
                        const int cur = d[idx(d0, x, y, dir)];
                        const Vec v = dirVec(static_cast<Dir>(dir));
                        const std::array<std::array<int, 3>, 3> next{{
                            {x + v.x, y + v.y, dir},
                            {x, y, (dir + 3) % 4},
                            {x, y, (dir + 1) % 4},
                        }};
                        for (auto [nx, ny, nd] : next) {
                            if (nx < -R || nx > R || ny < -R || ny > R) continue;
                            auto& cell = d[idx(d0, nx, ny, nd)];
                            if (cell != Far) continue;
                            cell = static_cast<std::uint8_t>(cur + 1);
                            q.push_back({nx, ny, nd});
                        }
                    }
                }
            }
            int get(Dir from, Vec delta, int to) const {
                if (delta.x < -R || delta.x > R || delta.y < -R || delta.y > R) return Far;
                return d[idx(static_cast<int>(from), delta.x, delta.y, to)];
            }
        };

        const PoseTable& poses() {
            static const PoseTable table;
            return table;
        }

        constexpr double WinScore = 100000.0;
        constexpr double DrawScore = -2000.0;   // ничья лучше поражения, но хуже ровной игры

        // Насколько клетка вне прямоугольника [lo, hi] (сумма выходов по осям).
        int outside(Vec p, Vec lo, Vec hi) {
            int s = 0;
            if (p.x < lo.x) s += lo.x - p.x;
            if (p.x > hi.x) s += p.x - hi.x;
            if (p.y < lo.y) s += lo.y - p.y;
            if (p.y > hi.y) s += p.y - hi.y;
            return s;
        }

        // Насколько нам выгодно подобрать бонус (в очках оценки).
        double bonusValue(BonusKind k) {
            switch (k) {
                case BonusKind::Heart:   return 900;   // +1 HP навсегда
                case BonusKind::Bolt:    return 800;   // -1 HP сопернику
                case BonusKind::Horse:   return 120;   // быстрее ходим
                case BonusKind::Ring:    return 40;
                case BonusKind::Reverse: return -80;   // мешает управлять
                case BonusKind::Tp:
                case BonusKind::Storm:                 // бьёт обоих - сам по себе не выгоден
                case BonusKind::Unknown: return 0;
            }
            return 0;
        }

        // Расстояние до центральных клеток (9..10) - поле сужается к ним.
        int toCentre(Vec p) {
            auto axis = [](int v) { return v < 9 ? 9 - v : (v > 10 ? v - 10 : 0); };
            return axis(p.x) + axis(p.y);
        }
    } // namespace

    // ---------------------------------------------------------------- модель соперника

    OpponentModel::OpponentModel() {
        for (int c = 0; c < 2; ++c) recompute(c);
    }

    int OpponentModel::context(const Game& g) {
        return Strategy::stepsToHit(g.f[0], g.f[1].pos) == 0 ? 1 : 0;
    }

    void OpponentModel::observe(int context, Act opponentAct) {
        auto& c = _counts[context];
        for (auto& v : c) v *= 0.9;                          // старые наблюдения постепенно забываются
        for (size_t i = 0; i < AllActs.size(); ++i)
            if (AllActs[i] == opponentAct) c[i] += 1.0;
        recompute(context);
    }

    void OpponentModel::recompute(int context) {
        constexpr double prior = 0.2;                        // пока данных нет - все действия равновероятны
        double sum = 0;
        for (double v : _counts[context]) sum += v + prior;
        for (size_t i = 0; i < AllActs.size(); ++i)
            _weights[context][i] = (_counts[context][i] + prior) / sum;
    }

    // ---------------------------------------------------------------- стратегия

    Strategy::Strategy(StrategyConfig config) : _config(config) {
        (void)poses();   // построить таблицу заранее, а не во время первого хода
    }

    int Strategy::stepsToReach(const Fighter& a, Vec cell) {
        if (!onBoard(cell)) return Far;
        int best = Far;
        for (int d1 = 0; d1 < 4; ++d1) best = std::min(best, poses().get(a.dir, cell - a.pos, d1));
        return best;
    }

    int Strategy::stepsToHit(const Fighter& a, Vec target) {
        int best = Far;
        // Перебираем позы (клетка q, направление d1), из которых удар попадает в target.
        for (int d1 = 0; d1 < 4; ++d1) {
            const Vec f = dirVec(static_cast<Dir>(d1));
            const Vec r = dirVec(turnRight(static_cast<Dir>(d1)));
            std::array<Vec, 3> rel{};
            int n = 0;
            switch (a.weapon) {
                case Weapon::Sword: rel = {f, f + r, f - r}; n = 3; break;
                case Weapon::Spear: rel[0] = f; rel[1] = f * 2; n = 2; break;
                case Weapon::Bow:   rel[0] = f * 3; rel[1] = f * 4; n = 2; break;   // лук: направление взгляда не важно
                case Weapon::Unknown: break;
            }
            for (int k = 0; k < n; ++k) {
                const Vec q = target - rel[k];
                if (!onBoard(q)) continue;
                if (a.weapon == Weapon::Bow) {
                    best = std::min(best, stepsToReach(a, q));
                } else {
                    best = std::min(best, poses().get(a.dir, q - a.pos, d1));
                }
            }
        }
        return best;
    }

    // Штраф за положение относительно сужающегося поля.
    double Strategy::zonePenalty(const Game& g, const Fighter& x) const {
        // Вне поля боец теряет 1 HP за каждый ход, пока не вернётся. Поэтому
        // штраф - как за 1 HP (1000) за каждое действие до ближайшей клетки поля.
        double pen = 0;
        if (g.boundsMin.x <= g.boundsMax.x && !g.inside(x.pos)) {
            const Vec in{std::clamp(x.pos.x, g.boundsMin.x, g.boundsMax.x),
                         std::clamp(x.pos.y, g.boundsMin.y, g.boundsMax.y)};
            pen += 1000.0 * stepsToReach(x, in);
        }
        const Vec lo = g.boundsMin + Vec{1, 1};
        const Vec hi = g.boundsMax - Vec{1, 1};
        if (lo.x > hi.x) return pen;                         // поля больше не будет - вне его все
        const int next = outside(x.pos, lo, hi);
        if (next > 0) {
            const int turnsLeft = (g.turn / 5 + 1) * 5 - g.turn;   // 1..5 ходов до сужения
            // Ближайшая клетка будущего поля и сколько действий до неё (с поворотами).
            const Vec safe{std::clamp(x.pos.x, lo.x, hi.x), std::clamp(x.pos.y, lo.y, hi.y)};
            const int steps = stepsToReach(x, safe);
            pen += 150.0 * next;
            // Не успеваем до сужения - каждый лишний ход снаружи стоит 1 HP.
            if (steps >= turnsLeft) pen += 1000.0 * (steps - turnsLeft + 1);
            // Запас на опоздание команд: на сервере они иногда выполняются на
            // 1-2 хода позже, и бот погибал на краю, который вот-вот отрежут.
            else if (steps + 2 >= turnsLeft) pen += 400.0 * (steps + 2 - turnsLeft + 1);
        }
        return pen;
    }

    double Strategy::evaluate(const Game& g) const {
        const Fighter& me = g.f[0];
        const Fighter& op = g.f[1];
        if (!me.alive && !op.alive) return DrawScore;
        if (!me.alive) return -WinScore + g.turn;    // проиграть позже - лучше
        if (!op.alive) return WinScore - g.turn;     // выиграть раньше - лучше

        // 1. Главное - разница в здоровье: при сжатии поля побеждает тот, у кого больше HP.
        double s = 1000.0 * (me.hp - op.hp) + 120.0 * me.hp;

        // 2. Сужающееся поле.
        s -= zonePenalty(g, me);
        s += 0.8 * zonePenalty(g, op);

        // Соперник с Ring отбрасывает соседей (в матче нас отбросило за поле) - не стоим рядом.
        const int cheb = std::max(std::abs(me.pos.x - op.pos.x), std::abs(me.pos.y - op.pos.y));
        if (op.ring && cheb <= 1) s -= 700.0;
        if (me.ring && cheb <= 1) s += 300.0;

        // 3. Темп: кто быстрее сможет ударить.
        const int mine = std::min(stepsToHit(me, op.pos), 40);
        const int theirs = std::min(stepsToHit(op, me.pos), 40);
        s += 40.0 * (std::min(theirs, 8) - std::min(mine, 8));   // кто ближе к удару
        if (me.hp <= op.hp) s -= 12.0 * mine;               // не впереди по HP - идём в бой
        else s += 12.0 * std::min(theirs, 4);               // впереди - держим дистанцию

        // 4. Бонусы: каждый шаг к полезному бонусу ценен (линейно), а вклад
        //    соперника вычитается - кто ближе, тот и выигрывает гонку.
        //    В реальных матчах соперники брали Heart и побеждали за счёт лишнего HP.
        const Vec nextLo = g.boundsMin + Vec{1, 1};
        const Vec nextHi = g.boundsMax - Vec{1, 1};
        for (const auto& b : g.bonuses) {
            if (!b.active || outside(b.pos, nextLo, nextHi) > 0) continue;
            const double v = bonusValue(b.kind);
            if (v == 0) continue;
            const int dm = std::min(stepsToReach(me, b.pos), 30);
            const int dop = std::min(stepsToReach(op, b.pos), 30);
            auto near = [](int d) { return std::max(0.0, 1.0 - d / 30.0); };
            s += v * (near(dm) - near(dop));
        }

        // 5. Ближе к концу матча держимся центра, куда сжимается поле.
        if (g.turn >= 25) s -= 6.0 * toCentre(me.pos);
        return s;
    }

    // Значение нашего действия: смесь худшего и ожидаемого ответа соперника.
    double Strategy::actionValue(const Game& g, Act mine, int depth, const OpponentModel* model, long& nodes) const {
        static const OpponentModel uniform;
        std::array<double, 6> w = (model ? *model : uniform).weights(OpponentModel::context(g));
        if (_config.policy) {
            // Прогноз ответа: смесь «как сыграл бы лидер рейтинга» и наблюдений за этим соперником.
            const auto p = _config.policy->weights(g, 1);
            for (size_t i = 0; i < w.size(); ++i) w[i] = _config.policyMix * p[i] + (1 - _config.policyMix) * w[i];
        }
        double worst = std::numeric_limits<double>::infinity();
        double expected = 0;
        for (size_t i = 0; i < AllActs.size(); ++i) {
            const double v = search(step(g, mine, AllActs[i]), depth - 1, model, nodes);
            worst = std::min(worst, v);
            expected += w[i] * v;
        }
        return _config.pessimism * worst + (1 - _config.pessimism) * expected;
    }

    double Strategy::search(const Game& g, int depth, const OpponentModel* model, long& nodes) const {
        ++nodes;
        if (depth == 0 || g.finished()) return evaluate(g);
        double best = -std::numeric_limits<double>::infinity();
        for (Act mine : AllActs) best = std::max(best, actionValue(g, mine, depth, model, nodes));
        return best;
    }

    // Значение действия `mine`, которое выполнится после наших команд из очереди.
    // На ходах очереди наше действие известно, а соперника - нет: перебираем его ответы.
    double Strategy::afterPending(const Game& g, std::span<const Act> pending, Act mine, int depth,
                                  const OpponentModel* model, long& nodes) const {
        if (pending.empty() || g.finished()) return actionValue(g, mine, depth, model, nodes);
        static const OpponentModel uniform;
        std::array<double, 6> w = (model ? *model : uniform).weights(OpponentModel::context(g));
        if (_config.policy) {
            const auto p = _config.policy->weights(g, 1);
            for (size_t i = 0; i < w.size(); ++i) w[i] = _config.policyMix * p[i] + (1 - _config.policyMix) * w[i];
        }
        double worst = std::numeric_limits<double>::infinity();
        double expected = 0;
        for (size_t i = 0; i < AllActs.size(); ++i) {
            const double v = afterPending(step(g, pending.front(), AllActs[i]), pending.subspan(1), mine,
                                          depth, model, nodes);
            worst = std::min(worst, v);
            expected += w[i] * v;
        }
        return _config.pessimism * worst + (1 - _config.pessimism) * expected;
    }

    Decision Strategy::decide(const Game& g, const OpponentModel* model, std::span<const Act> pending) const {
        Decision d;
        d.score = -std::numeric_limits<double>::infinity();
        // Не больше 2 команд в очереди, и с очередью смотрим на ход меньше, чтобы успевать.
        if (pending.size() > 2) pending = pending.first(2);
        // С одной командой в очереди глубина та же (~60 мс), с двумя - на ход меньше.
        const int depth = std::max(1, _config.depth - (pending.size() >= 2 ? 1 : 0));
        for (size_t i = 0; i < AllActs.size(); ++i) {
            d.scores[i] = afterPending(g, pending, AllActs[i], depth, model, d.nodes);
            // Строго больше: при равенстве остаётся действие, стоящее раньше в AllActs.
            if (d.scores[i] > d.score) {
                d.score = d.scores[i];
                d.act = AllActs[i];
            }
        }
        return d;
    }

} // namespace bot
