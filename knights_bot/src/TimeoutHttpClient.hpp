#pragma once
// HTTP-клиент для kf::Client с таймаутами.
//
// Стандартный kf::http::CprHttpClient из SDK не задаёт таймаутов: когда сервер
// перестаёт отвечать, запрос может висеть минутами. В реальных матчах так
// было дважды: запрос в лобби завис на 509 с (матч начался без нас), а запрос
// состояния матча завис, и бот 10 ходов не видел игру. Этот клиент - тот же
// код, что в SDK, но с ограничением времени: долгий опрос лобби (сервер
// держит его до 60 с) - 75 с, остальные запросы - 5 с.
#include "kf/sdk/http/IHttpClient.hpp"

namespace bot {

    class TimeoutHttpClient final : public kf::http::IHttpClient {
    public:
        [[nodiscard]] auto get(std::string_view url, std::string_view bearerToken)
            -> kf::Result<kf::http::HttpResponse> override;
        [[nodiscard]] auto post(std::string_view url, std::string body, std::string_view contentType,
                                std::string_view bearerToken) -> kf::Result<kf::http::HttpResponse> override;
        [[nodiscard]] auto postMultipart(std::string_view url, const kf::http::MultipartFile& file,
                                         std::string_view bearerToken) -> kf::Result<kf::http::HttpResponse> override;
    };

} // namespace bot
