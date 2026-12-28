// Поток событий матча (SSE), который можно закрыть.
//
// Стандартный kf::http::CprEventStream из SDK читает поток, пока сервер не
// закроет соединение, а сервер после конца матча его не закрывает. Без этого
// класса каждое завершённое соединение оставалось висеть, и в следующих матчах
// кадры начинали приходить с задержкой в секунды (видно в журналах бота).
//
// Этот класс делает то же, что CprEventStream, но проверяет флаг отмены в
// функции прогресса libcurl (она вызывается и тогда, когда данных нет) и
// прерывает передачу, когда флаг поднят.

#pragma once

#include "kf/sdk/http/IEventStream.hpp"

#include <atomic>
#include <memory>
#include <string>

namespace bot {

    class CancellableEventStream final : public kf::http::IEventStream {
    public:
        CancellableEventStream(std::string url, std::shared_ptr<std::atomic<bool>> cancel);
        [[nodiscard]] auto run(const FrameHandler& handler) -> kf::http::SseOutcome override;

    private:
        std::string _url;
        std::shared_ptr<std::atomic<bool>> _cancel;
    };

} // namespace bot
