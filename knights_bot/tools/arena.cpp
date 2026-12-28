// Офлайн-арена: матчи в симуляторе (src/Game.cpp) без сервера.
//
// Наш бот (Strategy + OpponentModel) играет против простых соперников:
//   * random   - случайные действия;
//   * greedy   - бьёт, если соперник в зоне удара, иначе делает действие,
//                которое быстрее всего выводит на удар;
//   * shielder - как greedy, но под угрозой удара всегда поднимает щит
//                (так играет, например, Goose на сервере);
//   * depth1   - наша же стратегия, но с глубиной 1 и без модели соперника.
// Старт как на сервере: (1,1) смотрит на восток, (18,18) - на запад, у бойцов
// разное оружие и разные предметы, два разных бонуса в (5,14) и (14,5).
//
// Запуск: ./arena [число_матчей_на_соперника] [глубина] [pessimism] [учить_соперника 0/1]

#include "Game.hpp"
#include "Strategy.hpp"

#include "TopPolicy.hpp"

#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace bot;

namespace {
    struct Player {
        virtual ~Player() = default;
        virtual void reset() {}
        virtual Act act(const Game& g) = 0;                       // g - со своей точки зрения
        virtual void observe(const Game& before, Act opponentAct) { (void)before; (void)opponentAct; }
    };

    // Играет «как лидеры рейтинга»: действие по модели TopPolicy
    // (случайно по её вероятностям или самое частое).
    struct TopImitator : Player {
        const TopPolicy& policy;
        std::mt19937& rng;
        bool sample;
        TopImitator(const TopPolicy& p, std::mt19937& r, bool s) : policy(p), rng(r), sample(s) {}
        Act act(const Game& g) override {
            const auto w = policy.weights(g, 0);
            if (!sample) return AllActs[std::max_element(w.begin(), w.end()) - w.begin()];
            std::discrete_distribution<int> d(w.begin(), w.end());
            return AllActs[d(rng)];
        }
    };

    struct Ours : Player {
        Strategy strategy;
        OpponentModel model;
        bool learn;
        Ours(int depth, bool learnOpponent, double pessimism = StrategyConfig{}.pessimism,
             const TopPolicy* policy = nullptr, double mix = StrategyConfig{}.policyMix)
            : strategy(StrategyConfig{depth, pessimism, policy, mix}), learn(learnOpponent) {}
        void reset() override { model = OpponentModel{}; }
        Act act(const Game& g) override { return strategy.decide(g, learn ? &model : nullptr, pending).act; }
        std::vector<Act> pending;   // режим задержки: команды, которые ещё не выполнены
        bool usePending = true;
        void observe(const Game& before, Act a) override { model.observe(OpponentModel::context(before), a); }
    };

    Act greedyAct(const Game& g) {
        const Fighter& me = g.f[0];
        if (Strategy::stepsToHit(me, g.f[1].pos) == 0) return Act::HitMain;
        Act best = Act::Move;
        int bestSteps = 1000;
        for (Act a : {Act::Move, Act::TurnLeft, Act::TurnRight}) {
            const Game n = step(g, a, Act::Wait);
            int s = Strategy::stepsToHit(n.f[0], n.f[1].pos);
            if (!n.inside(n.f[0].pos)) s += 50;
            if (s < bestSteps) { bestSteps = s; best = a; }
        }
        return best;
    }

    struct Greedy : Player {
        Act act(const Game& g) override { return greedyAct(g); }
    };

    struct Shielder : Player {
        Act act(const Game& g) override {
            const bool threatened = Strategy::stepsToHit(g.f[1], g.f[0].pos) == 0;
            if (threatened && g.f[0].offhand == Offhand::Shield) return Act::HitOff;
            return greedyAct(g);
        }
    };

    struct Random : Player {
        std::mt19937& rng;
        explicit Random(std::mt19937& r) : rng(r) {}
        Act act(const Game&) override { return AllActs[std::uniform_int_distribution<int>(0, 5)(rng)]; }
    };

    Game mirror(const Game& g) {
        Game m = g;
        std::swap(m.f[0], m.f[1]);
        return m;
    }

    Game newGame(std::mt19937& rng, bool forceShield) {
        Game g;
        std::array<Weapon, 3> w{Weapon::Sword, Weapon::Spear, Weapon::Bow};
        std::array<Offhand, 3> o{Offhand::Shield, Offhand::Hammer, Offhand::Hook};
        std::shuffle(w.begin(), w.end(), rng);
        std::shuffle(o.begin(), o.end(), rng);
        if (forceShield) std::swap(o[1], *std::find(o.begin(), o.end(), Offhand::Shield));
        g.f[0] = Fighter{{1, 1}, Dir::East, 3, 3, true, w[0], o[0]};
        g.f[1] = Fighter{{18, 18}, Dir::West, 3, 3, true, w[1], o[1]};
        std::array<BonusKind, 7> b{BonusKind::Heart, BonusKind::Horse, BonusKind::Reverse, BonusKind::Ring,
                                   BonusKind::Tp, BonusKind::Bolt, BonusKind::Storm};
        std::shuffle(b.begin(), b.end(), rng);
        g.bonuses[0] = Bonus{{5, 14}, b[0], 1, true};
        g.bonuses[1] = Bonus{{14, 5}, b[1], 1, true};
        return g;
    }

    // Наш бот всегда f[0]; side=1 - он стартует из (18,18).
    // 1 - победа нашего, 0 - ничья, -1 - поражение.
    // lag=true: команды нашего бота выполняются на ход позже (как бывает на сервере).
    int play(Player& ours, Player& rival, std::mt19937& rng, int side, bool shieldRival, bool lag = false) {
        Game g = newGame(rng, shieldRival);
        if (side == 1) {
            std::swap(g.f[0].pos, g.f[1].pos);
            std::swap(g.f[0].dir, g.f[1].dir);
        }
        ours.reset();
        rival.reset();
        auto* o = dynamic_cast<Ours*>(&ours);
        Act queued = Act::Wait;
        for (int t = 0; t < 80 && !g.finished(); ++t) {
            Act a;
            if (lag && o) {
                o->pending.clear();
                if (o->usePending && queued != Act::Wait) o->pending.push_back(queued);
                const Act next = ours.act(g);
                a = queued;          // выполняется команда, отправленная ходом раньше
                queued = next;
            } else {
                a = ours.act(g);
            }
            const Act b = rival.act(mirror(g));
            ours.observe(g, b);
            rival.observe(mirror(g), a);
            g = step(g, a, b);
        }
        if (g.f[0].alive && !g.f[1].alive) return 1;
        if (!g.f[0].alive && g.f[1].alive) return -1;
        return 0;
    }
}

int main(int argc, char** argv) {
    const int games = argc > 1 ? std::atoi(argv[1]) : 100;
    const int depth = argc > 2 ? std::atoi(argv[2]) : 3;
    std::mt19937 rng(12345);

    const double pessimism = argc > 3 ? std::atof(argv[3]) : StrategyConfig{}.pessimism;
    const bool learn = argc > 4 ? std::atoi(argv[4]) != 0 : true;
    // 5-й аргумент - файл с ходами лидеров (data/strong/top_moves.txt), 6-й - доля модели в прогнозе.
    TopPolicy policy;
    const bool havePolicy = argc > 5 && policy.load(argv[5]);
    const double mix = argc > 6 ? std::atof(argv[6]) : StrategyConfig{}.policyMix;
    if (havePolicy) std::cout << "Модель лидеров: " << policy.samples() << " ходов, доля в прогнозе " << mix << "\n";
    Ours me(depth, learn, pessimism, havePolicy ? &policy : nullptr, mix);
    const bool onlyStrong = std::getenv("ARENA_STRONG") != nullptr;
    {
        const Game g = newGame(rng, false);
        const auto t0 = std::chrono::steady_clock::now();
        const auto d = me.strategy.decide(g, &me.model);
        const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::cout << "Глубина " << depth << ": одно решение " << ms << " мс, позиций " << d.nodes << "\n";
    }

    Random random(rng);
    Greedy greedy;
    Shielder shielder;
    Ours shallow(1, false);
    TopImitator topSample(policy, rng, true), topMax(policy, rng, false);
    Ours baseline(depth, true, 0.7);   // наш бот без модели лидеров - для сравнения
    Ours baselineTop(depth, true, 0.7, havePolicy ? &policy : nullptr, 0.6);   // наш поиск + модель лидеров
    struct Rival { std::string name; Player* p; bool shield; };
    std::vector<Rival> rivals;
    if (!onlyStrong) {
        rivals = {{"random", &random, false}, {"greedy", &greedy, false},
                  {"shielder (у соперника всегда щит)", &shielder, true}, {"depth1", &shallow, false}};
    }
    if (havePolicy) {
        rivals.push_back({"top-sample (ходы как у лидеров)", &topSample, false});
        rivals.push_back({"top-max (самый частый ход лидеров)", &topMax, false});
        rivals.push_back({"baseline (наш бот без модели лидеров)", &baseline, false});
        rivals.push_back({"baseline+top (поиск с моделью лидеров)", &baselineTop, false});
    }
    for (const auto& r : rivals) {
        int w = 0, dr = 0, l = 0;
        for (int i = 0; i < games; ++i) {
            const int res = play(me, *r.p, rng, i % 2, r.shield);   // чередуем стартовые углы
            (res > 0 ? w : res < 0 ? l : dr)++;
        }
        std::cout << "против " << r.name << ": побед " << w << ", ничьих " << dr << ", поражений " << l << "\n";
    }
    // Задержка команд на ход: с учётом очереди и без него.
    for (bool usePending : {true, false}) {
        me.usePending = usePending;
        int w = 0, dr = 0, l = 0;
        for (int i = 0; i < games; ++i) {
            const int res = play(me, greedy, rng, i % 2, false, true);
            (res > 0 ? w : res < 0 ? l : dr)++;
        }
        std::cout << "задержка на ход, " << (usePending ? "с учётом очереди" : "без учёта очереди")
                  << ", против greedy: побед " << w << ", ничьих " << dr << ", поражений " << l << "\n";
    }
    return 0;
}
