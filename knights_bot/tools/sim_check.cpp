// Проверка модели правил (src/Game.cpp) на настоящих матчах сервера.
//
// Берёт историю матча (GET /api/match/{id}/history - массив кадров), для
// каждого хода берёт состояние ДО хода и действия обоих бойцов из событий
// ActionPopped, прогоняет bot::step и сравнивает результат с тем, что
// записал сервер: позиции, направления, HP, живость.
//
// Запуск: ./sim_check history1.json history2.json ...

#include "Convert.hpp"
#include "Game.hpp"

#include "kf/sdk/Models.hpp"

#include <fstream>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <sstream>

namespace {
    bool ringInvolved(const kf::MatchEventFrame& prev, const kf::MatchEventFrame& cur) {
        for (const auto* fs : {&prev.state.fighter1, &prev.state.fighter2})
            for (const auto& b : fs->activeBonuses)
                if (b == "Ring") return true;
        for (const auto& e : cur.events)
            if (e.eventType.find("Ring") != std::string::npos) return true;
        return false;
    }
}

int main(int argc, char** argv) {
    long total = 0, exact = 0, skipped = 0;
    std::map<std::string, long> mismatch;
    int shown = 0;

    for (int a = 1; a < argc; ++a) {
        std::ifstream in(argv[a]);
        std::stringstream buf;
        buf << in.rdbuf();
        const auto json = nlohmann::json::parse(buf.str(), nullptr, false);
        if (!json.is_array()) continue;

        std::vector<kf::MatchEventFrame> frames;
        for (const auto& j : json)
            if (auto fr = kf::parseMatchEventFrame(j)) frames.push_back(*fr);

        int stormAt = 0;
        for (size_t i = 1; i < frames.size(); ++i) {
            const auto& prev = frames[i - 1];
            const auto& cur = frames[i];
            if (auto s = bot::stormFromEvents(prev)) stormAt = *s;
            if (cur.turnNumber != prev.turnNumber + 1 || ringInvolved(prev, cur)) { ++skipped; continue; }

            const std::string n1 = prev.state.fighter1.name;
            const std::string n2 = prev.state.fighter2.name;
            bot::Act a1 = bot::Act::Wait, a2 = bot::Act::Wait;
            for (const auto& e : cur.events) {
                if (e.eventType != "ActionPopped") continue;
                if (auto act = bot::parsePoppedAction(e.description)) {
                    if (e.subjectId == n1) a1 = *act;
                    if (e.subjectId == n2) a2 = *act;
                }
            }

            auto g = bot::fromMatchState(prev.state, n1, stormAt);
            auto want = bot::fromMatchState(cur.state, n1, stormAt);
            if (!g || !want) { ++skipped; continue; }
            const bot::Game got = bot::step(*g, a1, a2);

            ++total;
            bool ok = true;
            for (int k = 0; k < 2; ++k) {
                const auto& x = got.f[k];
                const auto& y = want->f[k];
                auto bad = [&](const std::string& what) {
                    ok = false;
                    ++mismatch[what];
                    if (shown < 15) {
                        ++shown;
                        std::cout << "  несовпадение (" << what << ") " << argv[a] << " ход " << cur.turnNumber
                                  << " боец " << (k == 0 ? n1 : n2) << ": модель (" << x.pos.x << "," << x.pos.y
                                  << ") hp" << x.hp << ", сервер (" << y.pos.x << "," << y.pos.y << ") hp" << y.hp
                                  << "; действия " << bot::actName(a1) << "/" << bot::actName(a2) << "\n";
                    }
                };
                if (!(x.pos == y.pos)) bad("позиция");
                if (x.dir != y.dir) bad("направление");
                if (x.hp != y.hp) bad("HP");
                if (x.alive != y.alive) bad("жив/мёртв");
            }
            if (!(got.boundsMin == want->boundsMin) || !(got.boundsMax == want->boundsMax)) {
                ok = false;
                ++mismatch["границы поля"];
            }
            if (ok) ++exact;
        }
    }

    std::cout << "Ходов проверено: " << total << ", пропущено (Ring/нет данных): " << skipped << "\n";
    std::cout << "Модель совпала с сервером полностью: " << exact << " ("
              << (total ? 100.0 * exact / total : 0.0) << "%)\n";
    for (const auto& [k, v] : mismatch) std::cout << "  расхождений по полю '" << k << "': " << v << "\n";
    return 0;
}
