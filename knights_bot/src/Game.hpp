// Модель игры KnightFight для бота: состояние поля и правила одного хода.
//
// Правила взяты из официальной документации SDK (docs/rules.ru.md) и проверены
// на записанных матчах сервера (см. tools/sim_check.cpp):
//   * North = y-1, South = y+1, East = x+1, West = x-1 (y растёт вниз);
//   * меч бьёт три клетки впереди (с диагоналями), копьё - 1-ю и 2-ю клетку
//     прямо, лук - 3-ю и 4-ю клетку по оси в сторону соперника (по большей
//     разнице координат, при равенстве - по горизонтали), направление взгляда
//     лучника не важно;
//   * атака попадает по клетке, где соперник стоит ПОСЛЕ перемещения;
//   * щит блокирует атаки основным оружием спереди от владельца щита;
//   * ход блокируется, если клетка занята в начале хода или оба бойца идут
//     в одну клетку;
//   * каждые 5 ходов поле сужается на клетку с каждой стороны, вне поля
//     боец теряет 1 HP за ход.

#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace bot {

    constexpr int BoardSize = 20;

    enum class Dir : std::uint8_t { North, East, South, West };
    enum class Act : std::uint8_t { Move, TurnLeft, TurnRight, HitMain, HitOff, Wait };
    enum class Weapon : std::uint8_t { Sword, Spear, Bow, Unknown };
    enum class Offhand : std::uint8_t { Shield, Hammer, Hook, Unknown };
    enum class BonusKind : std::uint8_t { Heart, Horse, Reverse, Ring, Tp, Bolt, Storm, Unknown };

    // Порядок важен только при равных оценках: тогда выбирается действие, стоящее раньше.
    constexpr std::array<Act, 6> AllActs{Act::Move, Act::TurnLeft, Act::TurnRight,
                                         Act::HitMain, Act::HitOff, Act::Wait};

    struct Vec {
        int x{0};
        int y{0};
        friend constexpr bool operator==(Vec a, Vec b) { return a.x == b.x && a.y == b.y; }
        friend constexpr Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y}; }
        friend constexpr Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y}; }
        friend constexpr Vec operator*(Vec a, int k) { return {a.x * k, a.y * k}; }
    };

    constexpr Vec dirVec(Dir d) {
        switch (d) {
            case Dir::North: return {0, -1};
            case Dir::East:  return {1, 0};
            case Dir::South: return {0, 1};
            case Dir::West:  return {-1, 0};
        }
        return {0, 0};
    }
    constexpr Dir turnLeft(Dir d)  { return static_cast<Dir>((static_cast<int>(d) + 3) % 4); }
    constexpr Dir turnRight(Dir d) { return static_cast<Dir>((static_cast<int>(d) + 1) % 4); }
    constexpr bool onBoard(Vec p) { return p.x >= 0 && p.y >= 0 && p.x < BoardSize && p.y < BoardSize; }
    constexpr int manhattan(Vec a, Vec b) {
        return (a.x > b.x ? a.x - b.x : b.x - a.x) + (a.y > b.y ? a.y - b.y : b.y - a.y);
    }

    struct Fighter {
        Vec pos;
        Dir dir{Dir::North};
        int hp{3};
        int maxHp{3};
        bool alive{true};
        Weapon weapon{Weapon::Unknown};
        Offhand offhand{Offhand::Unknown};
        bool horse{false};    // бонус Horse: Move на 2 клетки
        bool reverse{false};  // бонус Reverse: Move назад
        bool ring{false};     // бонус Ring: отталкивает соседних соперников (в step не моделируется)
        bool shield{false};   // щит поднят в этом ходу
    };

    struct Bonus {
        Vec pos;
        BonusKind kind{BonusKind::Unknown};
        int hp{1};
        bool active{false};   // лежит на поле (не подобран и не уничтожен)
    };

    constexpr int MaxBonuses = 4;

    struct Game {
        int turn{0};                 // номер последнего завершённого хода
        Vec boundsMin{0, 0};
        Vec boundsMax{BoardSize - 1, BoardSize - 1};
        std::array<Fighter, 2> f{};  // f[0] - наш боец, f[1] - соперник
        std::array<Bonus, MaxBonuses> bonuses{};
        int stormAt{0};              // ход, в который ударит отложенный Storm (0 - нет)

        [[nodiscard]] bool finished() const { return !f[0].alive || !f[1].alive; }
        [[nodiscard]] bool inside(Vec p) const {
            return p.x >= boundsMin.x && p.y >= boundsMin.y && p.x <= boundsMax.x && p.y <= boundsMax.y;
        }
    };

    /// Клетки, которые поразит основное оружие бойца `a`, если соперник стоит в `enemy`.
    /// Возвращает количество клеток (до 3), сами клетки пишет в `out`.
    int attackCells(const Fighter& a, Vec enemy, std::array<Vec, 3>& out);

    /// Закрывает ли поднятый щит защитника удар атакующего, стоящего в `attacker`.
    bool shieldBlocks(const Fighter& defender, Vec attacker);

    /// Один ход по правилам сервера: a0 - действие нашего бойца, a1 - соперника.
    Game step(const Game& g, Act a0, Act a1);

    std::string_view actName(Act a);

} // namespace bot
