#include "Convert.hpp"

#include "kf/sdk/Enums.hpp"

namespace bot {

    namespace {
        Dir toDir(const std::string& s) {
            if (auto d = kf::parseDirection(s)) {
                switch (*d) {
                    case kf::Direction::North: return Dir::North;
                    case kf::Direction::East:  return Dir::East;
                    case kf::Direction::South: return Dir::South;
                    case kf::Direction::West:  return Dir::West;
                }
            }
            return Dir::North;
        }

        Weapon toWeapon(const std::string& s) {
            if (auto w = kf::parseMainWeapon(s)) {
                switch (*w) {
                    case kf::MainWeapon::Sword: return Weapon::Sword;
                    case kf::MainWeapon::Spear: return Weapon::Spear;
                    case kf::MainWeapon::Bow:   return Weapon::Bow;
                }
            }
            return Weapon::Unknown;
        }

        Offhand toOffhand(const std::string& s) {
            if (auto o = kf::parseOffhandItem(s)) {
                switch (*o) {
                    case kf::OffhandItem::Shield:        return Offhand::Shield;
                    case kf::OffhandItem::Hammer:        return Offhand::Hammer;
                    case kf::OffhandItem::GrapplingHook: return Offhand::Hook;
                }
            }
            return Offhand::Unknown;
        }

        BonusKind toBonus(const std::string& s) {
            if (auto b = kf::parseBonusType(s)) {
                switch (*b) {
                    case kf::BonusType::Heart:   return BonusKind::Heart;
                    case kf::BonusType::Horse:   return BonusKind::Horse;
                    case kf::BonusType::Reverse: return BonusKind::Reverse;
                    case kf::BonusType::Ring:    return BonusKind::Ring;
                    case kf::BonusType::Tp:      return BonusKind::Tp;
                    case kf::BonusType::Bolt:    return BonusKind::Bolt;
                    case kf::BonusType::Storm:   return BonusKind::Storm;
                }
            }
            return BonusKind::Unknown;
        }

        Fighter toFighter(const kf::FighterState& s) {
            Fighter f;
            f.pos = {s.position.x, s.position.y};
            f.dir = toDir(s.direction);
            f.hp = s.hitPoints;
            f.maxHp = s.maxHitPoints;
            f.alive = s.isAlive && s.hitPoints > 0;
            f.weapon = toWeapon(s.mainWeapon);
            f.offhand = toOffhand(s.offhandItem);
            f.shield = s.isShieldActive;
            for (const auto& b : s.activeBonuses) {
                if (toBonus(b) == BonusKind::Horse) f.horse = true;
                if (toBonus(b) == BonusKind::Reverse) f.reverse = true;
                if (toBonus(b) == BonusKind::Ring) f.ring = true;
            }
            return f;
        }
    } // namespace

    std::optional<Game> fromMatchState(const kf::MatchState& s, const std::string& myName, int stormAt) {
        Game g;
        g.turn = s.turnNumber;
        g.boundsMin = {s.boundsMin.x, s.boundsMin.y};
        g.boundsMax = {s.boundsMax.x, s.boundsMax.y};
        if (s.fighter1.name == myName || s.fighter1.id == myName) {
            g.f[0] = toFighter(s.fighter1);
            g.f[1] = toFighter(s.fighter2);
        } else if (s.fighter2.name == myName || s.fighter2.id == myName) {
            g.f[0] = toFighter(s.fighter2);
            g.f[1] = toFighter(s.fighter1);
        } else {
            return std::nullopt;
        }
        int n = 0;
        for (const auto& b : s.bonuses) {
            if (b.isCollected || b.isDestroyed || n >= MaxBonuses) continue;
            g.bonuses[n++] = Bonus{{b.position.x, b.position.y}, toBonus(b.type), b.hitPoints, true};
        }
        g.stormAt = stormAt > s.turnNumber ? stormAt : 0;
        return g;
    }

    std::optional<Act> parsePoppedAction(const std::string& description) {
        const auto pos = description.rfind(" performed ");
        if (pos == std::string::npos) return std::nullopt;
        const std::string a = description.substr(pos + 11);
        if (a == "Move") return Act::Move;
        if (a == "TurnLeft") return Act::TurnLeft;
        if (a == "TurnRight") return Act::TurnRight;
        if (a == "HitMain") return Act::HitMain;
        if (a == "HitOffhand") return Act::HitOff;
        if (a == "Wait") return Act::Wait;
        return std::nullopt;
    }

    std::optional<int> stormFromEvents(const kf::MatchEventFrame& frame) {
        for (const auto& e : frame.events)
            if (e.eventType == "BonusCollected" && e.description.ends_with("picked up Storm"))
                return frame.turnNumber + 5;
        return std::nullopt;
    }

} // namespace bot
