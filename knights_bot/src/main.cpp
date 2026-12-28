// Бот для KnightFight (https://knights-fight.ru).
//
// Порядок работы (как в официальной документации SDK, docs/README.ru.md):
//   1. вход: kf::Client::login (при --register сначала регистрация бойца);
//   2. лобби: kf::Client::joinLobby - длинный запрос до 60 с, ждём соперника;
//   3. матч: поток событий kf::MatchStream - каждый завершённый ход приходит кадром;
//   4. на каждый новый ход считаем действие (Strategy) и отправляем одну
//      команду по UDP (kf::Client::sendCommand, подпись TOTP делает SDK).
//
// Запуск:
//   ./knights_bot --name ИМЯ --secret ПАРОЛЬ [--register] [--games N] [--depth 3]
// Имя и пароль можно передать и через переменные KF_BOT_NAME / KF_BOT_SECRET.

#include "CancellableStream.hpp"
#include "TimeoutHttpClient.hpp"
#include "TopPolicy.hpp"
#include "Convert.hpp"
#include "Game.hpp"
#include "Strategy.hpp"

#include "kf/sdk/Client.hpp"

#include <cpr/cpr.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <iomanip>
#include <iostream>
#include <functional>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {

    using Clock = std::chrono::steady_clock;

    struct Options {
        std::string name;
        std::string secret;
        std::string url = "https://knights-fight.ru/api";
        int udpPort = 5050;
        int games = 0;            // 0 - играть бесконечно
        int stopRank = 0;         // >0 - остановиться, когда место в рейтинге не ниже этого
        int maxLoss = 20;         // сколько рейтинга может стоить поражение (уточняется по матчам)
        std::string policyFile = "data/strong/top_moves.txt";      // ходы лидеров (модель TopPolicy)
        std::string learnedFile = "data/strong/learned_matches.txt";
        bool learn = true;        // дообучаться после каждого матча
        int floorRank = 0;        // >0 - не начинать матч, если поражение может опустить ниже этого места
        bool registerFirst = false;
        bool quiet = false;
        std::string watch;        // режим наблюдения: считать ходы за чужого бойца, ничего не отправляя
        bot::StrategyConfig strategy;
    };

    void usage() {
        std::cout <<
            "Использование: knights_bot --name ИМЯ --secret ПАРОЛЬ [опции]\n"
            "  --register        сначала зарегистрировать бойца (один раз)\n"
            "  --games N         сыграть N матчей и выйти (по умолчанию - без конца)\n"
            "  --stop-rank R     остановиться после матча, когда место в рейтинге R или выше\n"
            "  --floor-rank F    не начинать матч, если поражение может опустить ниже места F\n"
            "  --max-loss L      сколько рейтинга считать за одно поражение (по умолчанию 20)\n"
            "  --policy FILE     ходы лидеров для модели (по умолчанию data/strong/top_moves.txt)\n"
            "  --policy-mix X    доля модели лидеров в прогнозе ответа соперника, 0..1\n"
            "  --no-learn        не дообучаться после матчей\n"
            "  --depth D         глубина перебора, ходов вперёд (по умолчанию 3)\n"
            "  --pessimism P     доля худшего случая в оценке, 0..1 (по умолчанию 0.7)\n"
            "  --url URL         адрес API (по умолчанию https://knights-fight.ru/api)\n"
            "  --udp-port PORT   UDP-порт команд (по умолчанию 5050)\n"
            "  --quiet           не печатать каждый ход\n"
            "  --watch ИМЯ       наблюдение: найти идущий матч бойца ИМЯ и показывать,\n"
            "                    что выбрал бы наш бот на его месте (без входа и без команд)\n"
            "Имя и пароль можно задать переменными KF_BOT_NAME и KF_BOT_SECRET.\n";
    }

    std::optional<Options> parseArgs(int argc, char** argv) {
        Options o;
        if (const char* n = std::getenv("KF_BOT_NAME")) o.name = n;
        if (const char* s = std::getenv("KF_BOT_SECRET")) o.secret = s;
        for (int i = 1; i < argc; ++i) {
            const std::string a = argv[i];
            auto value = [&]() -> std::string {
                if (i + 1 >= argc) { std::cerr << "Нет значения для " << a << "\n"; std::exit(2); }
                return argv[++i];
            };
            if (a == "--name") o.name = value();
            else if (a == "--secret") o.secret = value();
            else if (a == "--url") o.url = value();
            else if (a == "--udp-port") o.udpPort = std::stoi(value());
            else if (a == "--games") o.games = std::stoi(value());
            else if (a == "--stop-rank") o.stopRank = std::stoi(value());
            else if (a == "--floor-rank") o.floorRank = std::stoi(value());
            else if (a == "--max-loss") o.maxLoss = std::stoi(value());
            else if (a == "--policy") o.policyFile = value();
            else if (a == "--policy-mix") o.strategy.policyMix = std::stod(value());
            else if (a == "--no-learn") o.learn = false;
            else if (a == "--depth") o.strategy.depth = std::stoi(value());
            else if (a == "--pessimism") o.strategy.pessimism = std::stod(value());
            else if (a == "--register") o.registerFirst = true;
            else if (a == "--quiet") o.quiet = true;
            else if (a == "--watch") { o.watch = value(); o.name = o.watch; }
            else if (a == "--help" || a == "-h") { usage(); std::exit(0); }
            else { std::cerr << "Неизвестный параметр: " << a << "\n"; usage(); return std::nullopt; }
        }
        if (o.name.empty() || (o.secret.empty() && o.watch.empty())) {
            std::cerr << "Нужны имя и пароль бойца.\n";
            usage();
            return std::nullopt;
        }
        return o;
    }

    kf::Command toCommand(bot::Act a) {
        switch (a) {
            case bot::Act::Move:      return kf::Command::Move;
            case bot::Act::TurnLeft:  return kf::Command::TurnLeft;
            case bot::Act::TurnRight: return kf::Command::TurnRight;
            case bot::Act::HitMain:   return kf::Command::HitMain;
            case bot::Act::HitOff:    return kf::Command::HitOff;
            case bot::Act::Wait:      break;
        }
        return kf::Command::Move;   // не используется: Wait не отправляется
    }

    char dirLetter(bot::Dir d) { return "NESW"[static_cast<int>(d)]; }

    const kf::FighterState* myFighter(const kf::MatchState& s, const std::string& name) {
        if (s.fighter1.name == name || s.fighter1.id == name) return &s.fighter1;
        if (s.fighter2.name == name || s.fighter2.id == name) return &s.fighter2;
        return nullptr;
    }

    // Результат матча с нашей точки зрения: "победа", "поражение", "ничья".
    std::string resultFor(const kf::MatchState& s, const std::string& name) {
        const bool first = (s.fighter1.name == name || s.fighter1.id == name);
        if (s.winner == "Fighter1") return first ? "победа" : "поражение";
        if (s.winner == "Fighter2") return first ? "поражение" : "победа";
        return "ничья (" + s.winner + ")";
    }

    // Строка таблицы рейтинга (GET /api/leaderboard).
    struct Standing {
        std::string name;
        int rank{0};
        int rating{0};
    };

    std::vector<Standing> leaderboard(const Options& opt, const std::string& query) {
        bot::TimeoutHttpClient http;
        const auto response = http.get(opt.url + "/leaderboard?" + query, {});
        std::vector<Standing> rows;
        if (!response || response->status != 200) return rows;
        const auto json = nlohmann::json::parse(response->body, nullptr, false);
        if (!json.is_array()) return rows;
        for (const auto& row : json) {
            if (!row.is_object() || !row.contains("rank") || !row["rank"].is_number_integer() ||
                !row.contains("rating") || !row["rating"].is_number()) continue;
            rows.push_back({row.value("name", ""), row["rank"].get<int>(), static_cast<int>(row["rating"].get<double>())});
        }
        return rows;
    }

    // Место и рейтинг бойца. rank == 0 - не удалось узнать.
    Standing myStanding(const Options& opt, const std::string& name) {
        std::string query;
        for (unsigned char c : name) {
            if (std::isalnum(c) || c == '_' || c == '-' || c == '.') query += static_cast<char>(c);
            else { char buf[4]; std::snprintf(buf, sizeof buf, "%%%02X", c); query += buf; }
        }
        for (const auto& row : leaderboard(opt, "search=" + query))
            if (row.name == name) return row;
        return {};
    }

    // Худшее место после поражения: сколько других бойцов будет с рейтингом
    // не ниже нашего за вычетом потери (при равенстве считаем, что они выше). 0 - не удалось узнать.
    int worstRankAfterLoss(const Options& opt, const std::string& name, int maxLoss) {
        const auto rows = leaderboard(opt, "limit=200");
        int mine = -1;
        for (const auto& r : rows) if (r.name == name) mine = r.rating;
        if (mine < 0) return 0;
        int ahead = 0;
        for (const auto& r : rows)
            if (r.name != name && r.rating >= mine - maxLoss) ++ahead;
        return ahead + 1;
    }

    // ---------------------------------------------------------- дообучение
    // После каждого матча: скачиваем историю нашего матча и новые матчи
    // 12 лучших игроков рейтинга (из их recentResults), добавляем ходы сильных
    // игроков в модель и дописываем их в файл - модель растёт от запуска к запуску.
    // Ходы Гроссмейстера весят втрое больше (задаётся при загрузке).
    void learnAfterMatch(const Options& opt, bot::TopPolicy& policy, std::set<std::string>& learned,
                         const std::string& ourMatch) {
        bot::TimeoutHttpClient http;
        std::set<std::string> strong;
        std::vector<std::string> todo{ourMatch};
        if (auto r = http.get(opt.url + "/leaderboard?limit=12", {}); r && r->status == 200) {
            const auto json = nlohmann::json::parse(r->body, nullptr, false);
            if (json.is_array()) {
                for (const auto& row : json) {
                    if (!row.is_object()) continue;
                    const std::string name = row.value("name", "");
                    strong.insert(name);
                    if (!row.contains("recentResults") || !row["recentResults"].is_array()) continue;
                    // Матчи Гроссмейстера - первыми.
                    for (const auto& m : row["recentResults"])
                        if (m.is_object() && m.contains("matchId") && m["matchId"].is_string()) {
                            if (name == "Гроссмейстер") todo.insert(todo.begin() + 1, m["matchId"].get<std::string>());
                            else todo.push_back(m["matchId"].get<std::string>());
                        }
                }
            }
        }
        if (strong.empty()) return;
        std::ofstream movesOut(opt.policyFile, std::ios::app);
        std::ofstream learnedOut(opt.learnedFile, std::ios::app);
        int matches = 0, moves = 0;
        for (const auto& id : todo) {
            if (matches >= 15) break;                      // не задерживаемся между матчами
            if (id.empty() || learned.contains(id)) continue;
            const auto r = http.get(opt.url + "/match/" + id + "/history", {});
            if (!r || r->status != 200) continue;
            const auto json = nlohmann::json::parse(r->body, nullptr, false);
            if (!json.is_array() || json.empty()) continue;
            // Матч ещё идёт - учимся позже, когда он закончится.
            const auto& last = json.back();
            if (!last.contains("state") || last["state"].value("status", "") != "Finished") continue;
            moves += policy.learnFromHistory(json, [&](const std::string& n) { return strong.contains(n); },
                                             movesOut ? &movesOut : nullptr);
            learned.insert(id);
            if (learnedOut) learnedOut << id << '\n';
            ++matches;
        }
        std::cout << "Обучение: +" << moves << " ходов лидеров из " << matches << " новых матчей, всего в модели "
                  << policy.samples() << "\n";
    }

    // ---------------------------------------------------------------- лобби

    // Возвращает id матча и имя соперника.
    // Ctrl+C / SIGTERM. Если просто завершить процесс, сервер оставляет бойца в
    // очереди лобби, находит ему соперника, и боец без управления проигрывает.
    // Поэтому при остановке бот сначала снимает отметку «готов» (joinLobby(false)).
    std::atomic<bool> g_stopRequested{false};
    extern "C" void onStopSignal(int) { g_stopRequested = true; }

    void startStopWatcher(kf::Client& client) {
        std::signal(SIGINT, onStopSignal);
        std::signal(SIGTERM, onStopSignal);
        std::thread([&client] {
            while (!g_stopRequested) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            std::cout << "\nОстанавливаемся: выходим из очереди лобби...\n";
            std::thread([&client] { (void)client.joinLobby(false); }).detach();
            std::this_thread::sleep_for(std::chrono::seconds(3));
            std::cout << "Бот остановлен.\n" << std::flush;
            std::_Exit(0);
        }).detach();
    }

    // Матчи, которые бот уже сыграл: статус лобби может ещё показывать законченный матч.
    std::set<std::string> g_playedMatches;

    // Идёт ли у бойца матч - по открытому GET /api/lobby/status с таймаутом 3 с.
    std::optional<std::pair<std::string, std::string>> liveMatch(const Options& opt, const std::string& name) {
        const auto r = cpr::Get(cpr::Url{opt.url + "/lobby/status"}, cpr::Timeout{3000});
        if (r.error.code != cpr::ErrorCode::OK || r.status_code != 200) return std::nullopt;
        const auto json = nlohmann::json::parse(r.text, nullptr, false);
        if (!json.is_object() || !json.contains("players") || !json["players"].is_array()) return std::nullopt;
        for (const auto& p : json["players"]) {
            if (!p.is_object() || p.value("name", "") != name) continue;
            if (p.contains("matchId") && p["matchId"].is_string() && !p["matchId"].get<std::string>().empty()) {
                const std::string opponent = p.contains("opponent") && p["opponent"].is_string() ? p["opponent"].get<std::string>() : "";
                return std::make_pair(p["matchId"].get<std::string>(), opponent);
            }
        }
        return std::nullopt;
    }

    // Ждёт матч. Запрос в лобби (долгий опрос до 60 с) идёт в отдельном потоке:
    // у HTTP-запросов SDK нет таймаута, и однажды запрос завис на 509 с - за это
    // время сервер начал наш матч, и боец 11 ходов простоял на месте. Поэтому
    // главный поток раз в 0.5 с сам проверяет статус лобби и сразу подключается
    // к начавшемуся матчу, даже если запрос в лобби ещё не вернулся.
    std::pair<std::string, std::string> waitForMatch(kf::Client& client, const Options& opt) {
        std::cout << "Ждём соперника в лобби...\n";
        struct Shared {
            std::mutex m;
            std::optional<std::pair<std::string, std::string>> found;
            std::atomic<bool> stop{false};
        };
        auto shared = std::make_shared<Shared>();
        std::thread([shared, &client, name = opt.name, secret = opt.secret] {
            auto relogin = [&] {
                std::cout << "Сессия устарела, входим заново.\n";
                if (auto l = client.login(name, secret); !l)
                    std::cerr << "Не удалось войти: " << l.error().message << "\n";
            };
            while (!shared->stop) {
                auto joined = client.joinLobby();
                if (shared->stop) return;
                if (joined) {
                    if (!joined->matchId.empty()) {
                        std::lock_guard lock(shared->m);
                        shared->found = std::make_pair(joined->matchId, joined->opponent);
                        return;
                    }
                    std::this_thread::sleep_for(std::chrono::seconds(1));
                    continue;
                }
                const auto& e = joined.error();
                if (e.code == kf::ErrorCode::Timeout) continue;   // 408: 60 с прошли, мы всё ещё в очереди
                if (e.code == kf::ErrorCode::Conflict) {          // 409: уже в матче - его найдёт главный поток
                    std::this_thread::sleep_for(std::chrono::seconds(1));
                    continue;
                }
                if (e.code == kf::ErrorCode::Unauthorised || e.message.find("not logged in") != std::string::npos ||
                    e.message.find("session expired") != std::string::npos) {
                    relogin();
                } else {
                    std::cerr << "Лобби: " << e.message << "\n";
                }
                std::this_thread::sleep_for(std::chrono::seconds(3));
            }
        }).detach();

        while (true) {
            {
                std::lock_guard lock(shared->m);
                if (shared->found && !g_playedMatches.contains(shared->found->first)) {
                    shared->stop = true;
                    g_playedMatches.insert(shared->found->first);
                    std::cout << "Матч найден: " << shared->found->first << ", соперник " << shared->found->second << "\n";
                    return *shared->found;
                }
            }
            if (auto live = liveMatch(opt, opt.name); live && !g_playedMatches.contains(live->first)) {
                shared->stop = true;
                g_playedMatches.insert(live->first);
                std::cout << "Матч найден: " << live->first << ", соперник " << live->second << "\n";
                return *live;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }

    // ---------------------------------------------------------------- матч

    class MatchPlayer {
    public:
        MatchPlayer(kf::Client& client, const Options& opt, const bot::Strategy& strategy, std::uint32_t& seq,
                    bot::OpponentModel& model)
            : _client(client), _opt(opt), _strategy(strategy), _seq(seq), _model(model) {}

        // Возвращает результат матча.
        //
        // Главный поток никогда не ждёт сеть дольше 100 мс: кадры приходят из
        // потока событий (его читает отдельный поток SDK), а запасной запрос
        // состояния по HTTP выполняется в отдельном потоке. Раньше этот запрос
        // делался прямо здесь и при подвисании DNS блокировал бота на секунды -
        // боец стоял на месте и погибал за пределами поля.
        std::string play(const std::string& matchId) {
            struct Fetch {
                std::mutex m;
                std::optional<kf::MatchState> state;
                std::atomic<bool> busy{false};
            };
            auto fetch = std::make_shared<Fetch>();
            auto requestState = [&] {
                if (fetch->busy.exchange(true)) return;           // запрос уже идёт
                std::thread([fetch, &client = _client, matchId] {
                    auto st = client.matchState(matchId);
                    std::lock_guard lock(fetch->m);
                    if (st) fetch->state = std::move(*st);
                    fetch->busy = false;
                }).detach();
            };
            auto takeState = [&]() -> std::optional<kf::MatchState> {
                std::lock_guard lock(fetch->m);
                auto st = std::move(fetch->state);
                fetch->state.reset();
                return st;
            };

            // Поток событий, который можно закрыть (CancellableStream.hpp).
            std::shared_ptr<std::atomic<bool>> cancel;
            kf::Result<std::unique_ptr<kf::MatchStream>> stream = std::unexpected(kf::Error{});
            auto closeStream = [&] {
                if (cancel) cancel->store(true);
                // Закрываем в отдельном потоке: закрытие ждёт, пока libcurl заметит флаг.
                if (stream && *stream) std::thread([p = std::move(*stream)]() mutable { p.reset(); }).detach();
            };
            auto openStream = [&] {
                closeStream();
                cancel = std::make_shared<std::atomic<bool>>(false);
                stream = _client.openStream(matchId, [c = cancel](const std::string& url) {
                    return std::make_unique<bot::CancellableEventStream>(url, c);
                });
            };
            struct Guard { std::function<void()> f; ~Guard() { f(); } } guard{closeStream};

            openStream();
            requestState();                                       // первое состояние - не дожидаясь хода
            auto lastFrame = Clock::now();
            auto lastProgress = Clock::now();
            while (true) {
                if (auto st = takeState()) {
                    const int before = _lastTurn;
                    if (onState(*st, nullptr)) return _result;
                    if (_lastTurn != before) lastProgress = Clock::now();
                }
                if (stream && *stream) {
                    auto frame = (*stream)->poll(std::chrono::milliseconds(100));
                    if (!frame) {
                        std::cerr << "Поток событий оборвался (" << frame.error().message << "), открываем заново.\n";
                        std::this_thread::sleep_for(std::chrono::milliseconds(200));
                        openStream();
                        continue;
                    }
                    if (frame->has_value()) {
                        lastFrame = Clock::now();
                        const int before = _lastTurn;
                        if (auto s = bot::stormFromEvents(**frame)) _stormAt = *s;
                        if (onState((*frame)->state, &(*frame)->events)) return _result;
                        if (_lastTurn != before) lastProgress = Clock::now();
                        continue;
                    }
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    openStream();
                }
                // Ход длится ~0.5 с. Кадра нет 0.7 с - спрашиваем состояние по HTTP (в фоне).
                if (Clock::now() - lastFrame > std::chrono::milliseconds(700)) requestState();
                // Поток молчит 3 с (так было при сбоях сервера) - открываем его заново.
                if (Clock::now() - lastFrame > std::chrono::seconds(3)) {
                    std::cerr << "Поток событий молчит 3 с, открываем заново.\n";
                    openStream();
                    lastFrame = Clock::now();
                }
                if (Clock::now() - lastProgress > std::chrono::seconds(60)) {
                    return "неизвестно (матч не продвигается 60 с)";
                }
            }
        }

    private:
        // Обрабатывает состояние после хода. true - матч закончен.
        bool onState(const kf::MatchState& st, const std::vector<kf::MatchEvent>* events) {
            if (st.status == "Finished" || (st.winner != "None" && !st.winner.empty())) {
                _result = resultFor(st, _opt.name);
                std::cout << "Матч окончен на ходу " << st.turnNumber << ": " << _result << "\n";
                return true;
            }
            if (st.turnNumber <= _lastTurn) return false;   // этот ход уже обработан
            _lastTurn = st.turnNumber;

            const kf::FighterState* me = myFighter(st, _opt.name);
            auto game = bot::fromMatchState(st, _opt.name, _stormAt);
            if (!me || !game) {
                std::cerr << "В матче нет бойца " << _opt.name << "\n";
                _result = "ошибка";
                return true;
            }
            // Учим модель соперника: что он сделал в этом ходу и в какой ситуации.
            if (events && _prevGame && _prevGame->turn + 1 == game->turn) {
                for (const auto& e : *events)
                    if (e.eventType == "ActionPopped" && e.subjectId != me->id)
                        if (auto a = bot::parsePoppedAction(e.description))
                            _model.observe(bot::OpponentModel::context(*_prevGame), *a);
            }
            _prevGame = *game;

            if (!game->f[0].alive) return false;
            const bool dryRun = !_opt.watch.empty();

            // Учёт наших команд в очереди сервера. Иногда сервер выполняет
            // команду не на следующем ходу, а через ход (она приходит чуть позже,
            // чем он забирает действие). Поэтому бот помнит отправленные, но ещё
            // не выполненные команды и выбирает действие, которое пойдёт ПОСЛЕ них.
            const auto now = Clock::now();
            if (!dryRun) {
                if (events) {
                    for (const auto& e : *events)
                        if (e.eventType == "ActionPopped" && e.subjectId == me->id) {
                            auto a = bot::parsePoppedAction(e.description);
                            if (a && *a != bot::Act::Wait && !_pending.empty()) _pending.pop_front();
                        }
                }
                // Потерянный пакет или пропущенный кадр: команда старше 1.2 с
                // уже выполнена или потеряна.
                while (!_pending.empty() && now - _pending.front().sentAt > std::chrono::milliseconds(1200))
                    _pending.pop_front();
                if (_pending.size() >= 2) {
                    log(*game, std::nullopt, 0, "в очереди уже 2 команды - ждём");
                    return false;
                }
                // Сброс отставания. Если слать по команде каждый ход, одна опоздавшая
                // команда оставляет бота на ход позади до конца матча (в реальных
                // матчах - до 97% ходов): он решает по устаревшей позиции и видит на
                // ход меньше. Пропуск отправки ничего не стоит: команда из очереди
                // выполнится на следующем ходу, а новую мы выберем по свежей позиции.
                // Ход теряется, только если и новая команда опоздает (это редко).
                // Не пропускаем только за полем - там каждый ход стоит 1 HP.
                if (!_pending.empty()) {
                    if (game->inside(game->f[0].pos)) {
                        log(*game, std::nullopt, 0, "сбрасываем отставание - ждём команду из очереди");
                        return false;
                    }
                }
            }
            std::vector<bot::Act> pending;
            for (const auto& p : _pending) pending.push_back(p.act);

            const bot::Decision d = _strategy.decide(*game, &_model, pending);

            if (!dryRun && d.act != bot::Act::Wait) {
                auto sent = _client.sendCommand(toCommand(d.act), _seq++);
                if (!sent) std::cerr << "Не удалось отправить команду: " << sent.error().message << "\n";
                else _pending.push_back({d.act, now});
            }
            // Время от получения кадра до отправки команды (решение + UDP).
            const double ms = std::chrono::duration<double, std::milli>(Clock::now() - now).count();
            log(*game, d, ms, pending.empty() ? "" : " (после " + std::to_string(pending.size()) + " команды в очереди)");
            return false;
        }

        void log(const bot::Game& g, const std::optional<bot::Decision>& d, double ms, const std::string& note) const {
            if (_opt.quiet) return;
            const auto& a = g.f[0];
            const auto& b = g.f[1];
            const auto now = Clock::now();
            const long gap = _lastLog.time_since_epoch().count() == 0 ? 0
                : static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(now - _lastLog).count());
            _lastLog = now;
            std::cout << "ход " << std::setw(2) << g.turn << " +" << std::setw(4) << gap << "мс"
                      << " | я (" << a.pos.x << "," << a.pos.y << ")" << dirLetter(a.dir) << " hp" << a.hp
                      << " | соперник (" << b.pos.x << "," << b.pos.y << ")" << dirLetter(b.dir) << " hp" << b.hp
                      << " | поле " << g.boundsMin.x << ".." << g.boundsMax.x << " | ";
            if (d) {
                std::cout << "-> " << bot::actName(d->act) << " (оценка " << static_cast<long>(d->score)
                          << ", " << std::fixed << std::setprecision(1) << ms << " мс)";
                std::cout.unsetf(std::ios::fixed);
            }
            std::cout << note << "\n";
        }

        kf::Client& _client;
        const Options& _opt;
        const bot::Strategy& _strategy;
        std::uint32_t& _seq;
        bot::OpponentModel& _model;
        std::optional<bot::Game> _prevGame;
        int _lastTurn{-1};
        struct Sent { bot::Act act; Clock::time_point sentAt; };
        std::deque<Sent> _pending;   // отправленные, но ещё не выполненные команды
        int _stormAt{0};
        mutable Clock::time_point _lastLog{};
        std::string _result{"неизвестно"};
    };

} // namespace

int main(int argc, char** argv) {
    std::cout.setf(std::ios::unitbuf);   // журнал ходов выводится сразу
    auto opt = parseArgs(argc, argv);
    if (!opt) return 2;

    kf::Config config(opt->url);    // все адреса API выводятся из базового URL
    config.udpPort = opt->udpPort;  // UDP-хост сервер сообщает при входе
    // Свой HTTP-клиент с таймаутами (TimeoutHttpClient.hpp): у стандартного их нет.
    kf::Client client(config, std::make_shared<bot::TimeoutHttpClient>());

    if (!opt->watch.empty()) {
        // Наблюдение: ищем идущий матч бойца и прогоняем его через тот же код,
        // что и в бою, но без отправки команд.
        const bot::Strategy strategy(opt->strategy);
        std::uint32_t seq = 1;
        bot::OpponentModel model;
        const auto deadline = Clock::now() + std::chrono::minutes(3);
        while (Clock::now() < deadline) {
            if (auto st = client.lobbyStatus()) {
                for (const auto& p : st->players) {
                    if (p.name == opt->watch && !p.matchId.empty()) {
                        std::cout << "Наблюдаем матч " << p.matchId << " за бойца " << opt->watch << "\n";
                        MatchPlayer player(client, *opt, strategy, seq, model);
                        const std::string result = player.play(p.matchId);
                        std::cout << "Итог для " << opt->watch << ": " << result << "\n";
                        return 0;
                    }
                }
            }
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        std::cerr << "Боец " << opt->watch << " не начал матч за 3 минуты.\n";
        return 1;
    }

    if (opt->registerFirst) {
        auto id = client.createChallenger(opt->name, opt->secret);
        if (id) std::cout << "Боец зарегистрирован, id " << *id << "\n";
        else std::cerr << "Регистрация не удалась (возможно, имя уже занято): " << id.error().message << "\n";
    }
    auto session = client.login(opt->name, opt->secret);
    if (!session) {
        std::cerr << "Не удалось войти: " << session.error().message
                  << "\nЕсли бойца ещё нет, запустите с --register.\n";
        return 1;
    }
    std::cout << "Вошли как " << session->name << ", UDP-сервер " << session->udpHost << ":" << opt->udpPort << "\n";

    startStopWatcher(client);

    // Модель лидеров рейтинга (TopPolicy.hpp) и список матчей, на которых она уже училась.
    bot::TopPolicy policy;
    policy.setPlayerWeight("Гроссмейстер", 3.0f);
    std::set<std::string> learned;
    if (policy.load(opt->policyFile)) {
        opt->strategy.policy = &policy;
        std::ifstream in(opt->learnedFile);
        for (std::string id; std::getline(in, id);) if (!id.empty()) learned.insert(id);
        std::cout << "Модель лидеров: " << policy.samples() << " ходов из " << learned.size() << " матчей\n";
    } else {
        std::cout << "Файл модели лидеров не найден (" << opt->policyFile << ") - играем без неё\n";
    }
    const bot::Strategy strategy(opt->strategy);
    std::uint32_t seq = 1;
    int wins = 0, losses = 0, draws = 0;
    // Модель для каждого соперника отдельно и между матчами сохраняется:
    // на сервере одни и те же боты встречаются много раз.
    std::map<std::string, bot::OpponentModel> models;
    // Сколько рейтинга можно потерять за одно поражение. Сначала 20 (с запасом),
    // потом - наибольшая потеря, замеченная в наших матчах.
    int maxLoss = opt->maxLoss;
    for (int game = 1; opt->games == 0 || game <= opt->games; ++game) {
        if (opt->floorRank > 0) {
            // Перед матчем: если поражение может опустить ниже floorRank, не играем,
            // а ждём, пока таблица изменится (другие бойцы тоже играют).
            bool announced = false;
            while (true) {
                const int worst = worstRankAfterLoss(*opt, opt->name, maxLoss);
                if (worst > 0 && worst <= opt->floorRank) break;
                if (!announced) {
                    std::cout << "Не играем: при поражении (-" << maxLoss << ") место может стать "
                              << (worst > 0 ? std::to_string(worst) : "неизвестным") << ", а нельзя ниже "
                              << opt->floorRank << ". Проверяем таблицу раз в минуту...\n";
                    announced = true;
                }
                std::this_thread::sleep_for(std::chrono::seconds(60));
            }
            if (announced) std::cout << "Таблица изменилась - снова играем.\n";
        }
        const Standing before = myStanding(*opt, opt->name);
        const auto [matchId, opponent] = waitForMatch(client, *opt);
        MatchPlayer player(client, *opt, strategy, seq, models[opponent]);
        const std::string result = player.play(matchId);
        if (opt->learn && opt->strategy.policy) learnAfterMatch(*opt, policy, learned, matchId);
        if (result == "победа") ++wins;
        else if (result == "поражение") ++losses;
        else ++draws;
        std::cout << "Итого: побед " << wins << ", поражений " << losses << ", прочих " << draws << "\n";
        if (opt->stopRank > 0 || opt->floorRank > 0) {
            const Standing after = myStanding(*opt, opt->name);
            const int rank = after.rank;
            std::cout << "Место в рейтинге: " << (rank > 0 ? std::to_string(rank) : "неизвестно");
            if (rank > 0 && before.rank > 0) {
                const int change = after.rating - before.rating;
                std::cout << ", рейтинг " << after.rating << " (" << (change >= 0 ? "+" : "") << change << ")";
                if (result == "поражение" && -change > maxLoss) maxLoss = -change;
            }
            std::cout << "\n";
            if (opt->stopRank > 0 && rank > 0 && rank <= opt->stopRank) {
                std::cout << "Цель достигнута (место " << rank << " <= " << opt->stopRank << "), останавливаемся.\n";
                break;
            }
        }
        std::cout << "\n";
    }
    return 0;
}
