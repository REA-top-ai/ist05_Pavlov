#include "CancellableStream.hpp"

#include "kf/sdk/http/SseFrameParser.hpp"

#include <cpr/cpr.h>

#include <utility>

namespace bot {

    CancellableEventStream::CancellableEventStream(std::string url, std::shared_ptr<std::atomic<bool>> cancel)
        : _url(std::move(url)), _cancel(std::move(cancel)) {}

    auto CancellableEventStream::run(const FrameHandler& handler) -> kf::http::SseOutcome {
        kf::http::SseFrameParser parser;
        try {
            const auto response = cpr::Get(
                cpr::Url{_url},
                cpr::Header{{"Accept", "text/event-stream"}},
                cpr::WriteCallback{[this, &parser, &handler](std::string data, intptr_t) {
                    if (_cancel->load()) return false;         // false прерывает передачу
                    try {
                        for (const auto& frame : parser.feed(data)) handler(frame);
                    } catch (...) {
                        // исключение не должно пройти через C-код libcurl
                    }
                    return true;
                }},
                cpr::ProgressCallback{[this](cpr::cpr_off_t, cpr::cpr_off_t, cpr::cpr_off_t, cpr::cpr_off_t, intptr_t) {
                    return !_cancel->load();                   // вызывается и без данных
                }},
                cpr::Timeout{0});
            if (_cancel->load()) return 200;                   // закрыли сами - это не ошибка
            if (response.error.code != cpr::ErrorCode::OK) return std::unexpected(response.error.message);
            return static_cast<int>(response.status_code);
        } catch (...) {
            return std::unexpected("The stream could not be read.");
        }
    }

} // namespace bot
