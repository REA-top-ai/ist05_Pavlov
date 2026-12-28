#pragma once
// Модель поведения сильнейших игроков рейтинга.
//
// Обучена на ходах восьми лидеров таблицы (data/strong/top_moves.txt:
// ~9600 ходов из 470 реальных матчей). Для позиции считается, какие действия
// лидеры выбирали в похожих позициях. Похожесть - по признакам с точки зрения
// ходящего: где соперник относительно его взгляда (вперёд/вправо), куда
// смотрит соперник, своё оружие и предмет, нужно ли уходить от сужения поля.
// Если точных совпадений мало, берётся более грубое описание позиции.
//
// Используется дважды:
//   1. в поиске - как прогноз ответа соперника (вместо равновероятного);
//   2. в арене (tools/arena.cpp) - как соперник, играющий «как лидеры».
#include "Game.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <ostream>
#include <string>
#include <unordered_map>

namespace bot {

    class TopPolicy {
    public:
        /// Вес ходов игрока при обучении (по умолчанию 1). Задавать до load().
        void setPlayerWeight(const std::string& name, float weight) { _playerWeight[name] = weight; }

        /// Загружает ходы лидеров. false - файл не найден или пуст.
        bool load(const std::string& path);

        /// Дообучение на истории матча (GET /api/match/{id}/history): добавляет
        /// ходы игроков, для которых isStrong(имя) == true. Каждый добавленный ход
        /// дописывается строкой в `out` (формат data/strong/top_moves.txt), чтобы
        /// модель продолжала расти между запусками. Возвращает число ходов.
        int learnFromHistory(const nlohmann::json& frames, const std::function<bool(const std::string&)>& isStrong,
                             std::ostream* out);
        [[nodiscard]] size_t samples() const { return _samples; }

        /// Вероятности действий (в порядке AllActs) для бойца g.f[who].
        [[nodiscard]] std::array<double, 6> weights(const Game& g, int who) const;

    private:
        using Counts = std::array<float, 6>;
        static constexpr int Levels = 4;
        static std::array<std::uint64_t, Levels> keys(int turn, int bmin, int bmax, int x, int y, int dir, int weapon,
                                                      int offhand, int ox, int oy, int odir, int ohp, int hp);
        void add(const std::array<int, 17>& v, float weight);
        float weightOf(const std::string& name) const {
            const auto it = _playerWeight.find(name);
            return it == _playerWeight.end() ? 1.0f : it->second;
        }
        std::map<std::string, float> _playerWeight;
        std::array<std::unordered_map<std::uint64_t, Counts>, Levels> _tables;
        Counts _all{};
        size_t _samples{0};
    };

} // namespace bot
