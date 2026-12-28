#include "TimeoutHttpClient.hpp"

#include <cpr/cpr.h>

#include <format>
#include <utility>

namespace bot {

    namespace {

        cpr::Header authorization(std::string_view token) {
            cpr::Header header;
            if (!token.empty()) header["Authorization"] = "Bearer " + std::string{token};
            return header;
        }

        // POST /api/lobby - долгий опрос: сервер отвечает 408 через 60 с, если соперника нет.
        cpr::Timeout timeoutFor(std::string_view url, bool isPost) {
            const bool lobbyPoll = isPost && url.ends_with("/lobby");
            return cpr::Timeout{lobbyPoll ? 75'000 : 5'000};
        }

        kf::Result<kf::http::HttpResponse> finish(const cpr::Response& r, std::string_view method, std::string_view url) {
            if (r.error.code != cpr::ErrorCode::OK) {
                return std::unexpected(kf::makeError(kf::ErrorCode::Transport,
                                                     std::format("{} {} failed: {}", method, url, r.error.message)));
            }
            return kf::http::HttpResponse{static_cast<int>(r.status_code), r.text};
        }

    } // namespace

    auto TimeoutHttpClient::get(std::string_view url, std::string_view bearerToken)
        -> kf::Result<kf::http::HttpResponse> {
        cpr::Session session;
        session.SetUrl(cpr::Url{std::string{url}});
        session.SetHeader(authorization(bearerToken));
        session.SetTimeout(timeoutFor(url, false));
        session.SetConnectTimeout(cpr::ConnectTimeout{3'000});
        return finish(session.Get(), "GET", url);
    }

    auto TimeoutHttpClient::post(std::string_view url, std::string body, std::string_view contentType,
                                 std::string_view bearerToken) -> kf::Result<kf::http::HttpResponse> {
        auto header = authorization(bearerToken);
        header["Content-Type"] = std::string{contentType};
        cpr::Session session;
        session.SetUrl(cpr::Url{std::string{url}});
        session.SetHeader(header);
        session.SetBody(cpr::Body{std::move(body)});
        session.SetTimeout(timeoutFor(url, true));
        session.SetConnectTimeout(cpr::ConnectTimeout{3'000});
        return finish(session.Post(), "POST", url);
    }

    auto TimeoutHttpClient::postMultipart(std::string_view url, const kf::http::MultipartFile& file,
                                          std::string_view bearerToken) -> kf::Result<kf::http::HttpResponse> {
        cpr::Session session;
        session.SetUrl(cpr::Url{std::string{url}});
        session.SetHeader(authorization(bearerToken));
        session.SetMultipart(cpr::Multipart{
            cpr::Part{file.fieldName, cpr::Buffer{file.data.begin(), file.data.end(), file.fileName.c_str()},
                      file.contentType}});
        session.SetTimeout(cpr::Timeout{30'000});
        return finish(session.Post(), "POST", url);
    }

} // namespace bot
