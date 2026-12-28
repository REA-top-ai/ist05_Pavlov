// Стратегия бота: перебор вариантов на несколько ходов вперёд по модели
// правил (Game.hpp) и оценка получившихся позиций.
//
// Идея:
//   * ходы обоих бойцов выполняются одновременно, поэтому для каждого нашего
//     действия перебираем все 6 ответов соперника;
//   * значение действия = pessimism * (худший ответ) + (1 - pessimism) * (ожидаемый ответ),
//     где "ожидаемый" считается с вероятностями из модели соперника
//     (OpponentModel - как часто он делал каждое действие в похожей ситуации);
//   * на следующем ходу мы уже видим, что сделал соперник, поэтому глубже
//     снова выбираем максимум по своим действиям;
//   * в листьях - оценочная функция evaluate().

#pragma once

#include "Game.hpp"

#include <array>
#include <span>

namespace bot {

    class TopPolicy;

    struct StrategyConfig {
        int depth = 3;            // на сколько ходов смотрим вперёд
        double pessimism = 0.7;   // доля худшего случая в оценке хода
        // Модель лидеров рейтинга (TopPolicy.hpp): прогноз ответа соперника.
        const TopPolicy* policy = nullptr;
        double policyMix = 0.9;   // доля модели лидеров в прогнозе (остальное - модель этого соперника); подобрано в арене
    };

    /// Запоминает, что соперник делает в двух ситуациях:
    /// 0 - мы не можем ударить его прямо сейчас, 1 - можем (ему грозит удар).
    /// Например, бот, который всегда поднимает щит под угрозой, быстро
    /// получает вероятность HitOff около 1 в ситуации 1.
    class OpponentModel {
    public:
        OpponentModel();
        static int context(const Game& g);          // ситуация с точки зрения f[0]
        void observe(int context, Act opponentAct); // соперник сделал opponentAct
        [[nodiscard]] const std::array<double, 6>& weights(int context) const { return _weights[context]; }

    private:
        void recompute(int context);
        std::array<std::array<double, 6>, 2> _counts{};   // в порядке AllActs, со старением
        std::array<std::array<double, 6>, 2> _weights{};  // вероятности
    };

    struct Decision {
        Act act{Act::Wait};
        double score{0};
        std::array<double, 6> scores{};  // оценки действий в порядке AllActs
        long nodes{0};                   // сколько позиций просмотрено
    };

    class Strategy {
    public:
        explicit Strategy(StrategyConfig config = {});

        /// Лучшее действие для бойца f[0]. Без модели соперник считается равновероятным.
        /// `pending` - наши уже отправленные, но ещё не выполненные команды: они
        /// выполнятся раньше выбираемого действия (сервер иногда выполняет
        /// команды с опозданием на ход).
        [[nodiscard]] Decision decide(const Game& g, const OpponentModel* model = nullptr,
                                      std::span<const Act> pending = {}) const;

        /// Оценка позиции с точки зрения f[0] (больше - лучше).
        [[nodiscard]] double evaluate(const Game& g) const;

        /// Сколько действий (поворотов и шагов) нужно бойцу `a`, чтобы клетка
        /// `target` оказалась в зоне его основного оружия. 0 - может бить сразу.
        [[nodiscard]] static int stepsToHit(const Fighter& a, Vec target);

        /// Сколько действий нужно бойцу, чтобы встать на клетку `cell`.
        [[nodiscard]] static int stepsToReach(const Fighter& a, Vec cell);

    private:
        double actionValue(const Game& g, Act mine, int depth, const OpponentModel* model, long& nodes) const;
        double search(const Game& g, int depth, const OpponentModel* model, long& nodes) const;
        double afterPending(const Game& g, std::span<const Act> pending, Act mine, int depth,
                            const OpponentModel* model, long& nodes) const;
        double zonePenalty(const Game& g, const Fighter& x) const;
        StrategyConfig _config;
    };

} // namespace bot
