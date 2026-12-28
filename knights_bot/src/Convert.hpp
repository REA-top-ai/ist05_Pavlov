// Перевод моделей SDK (kf::MatchState, kf::MatchEvent) в модель бота.

#pragma once

#include "Game.hpp"

#include "kf/sdk/Models.hpp"

#include <optional>
#include <string>

namespace bot {

    /// Строит Game, где f[0] - боец с именем `myName`. Пусто, если такого бойца нет.
    /// `stormAt` - ход отложенного удара Storm, который бот отслеживает по событиям.
    std::optional<Game> fromMatchState(const kf::MatchState& s, const std::string& myName, int stormAt);

    /// Действие из описания события ActionPopped ("<имя> performed Move" и т.п.).
    std::optional<Act> parsePoppedAction(const std::string& description);

    /// Если в кадре кто-то подобрал Storm - возвращает ход отложенного удара.
    std::optional<int> stormFromEvents(const kf::MatchEventFrame& frame);

} // namespace bot
