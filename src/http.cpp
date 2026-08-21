#include "http.hpp"

#include <iomanip>
#include <sstream>
#include <stdexcept>

#include <ixwebsocket/IXHttpClient.h>

namespace bili_live::http {
namespace {

std::string append_query(std::string_view url, const std::map<std::string, std::string>& query) {
    if (query.empty()) {
        return std::string(url);
    }
    std::string out(url);
    out.push_back(out.find('?') == std::string::npos ? '?' : '&');
    out.append(form_encode(query));
    return out;
}

ix::WebSocketHttpHeaders to_ix_headers(const std::map<std::string, std::string>& headers) {
    ix::WebSocketHttpHeaders out;
    for (const auto& [key, value] : headers) {
        if (!value.empty()) {
            out[key] = value;
        }
    }
    return out;
}

} // namespace

std::string url_encode(std::string_view value) {
    std::ostringstream encoded;
    encoded << std::uppercase << std::hex << std::setfill('0');
    for (const unsigned char ch : value) {
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            encoded << static_cast<char>(ch);
        } else {
            encoded << '%' << std::setw(2) << static_cast<int>(ch);
        }
    }
    return encoded.str();
}

std::string form_encode(const std::map<std::string, std::string>& values) {
    std::string body;
    bool first = true;
    for (const auto& [key, value] : values) {
        if (!first) {
            body.push_back('&');
        }
        first = false;
        body.append(url_encode(key));
        body.push_back('=');
        body.append(url_encode(value));
    }
    return body;
}

std::string cookie_header(const std::string& sessdata, const std::string& bili_jct, const std::string& buvid3) {
    std::string cookie;
    auto append = [&cookie](std::string_view key, const std::string& value) {
        if (value.empty()) {
            return;
        }
        if (!cookie.empty()) {
            cookie.append("; ");
        }
        cookie.append(key);
        cookie.push_back('=');
        cookie.append(value);
    };
    append("SESSDATA", sessdata);
    append("bili_jct", bili_jct);
    append("buvid3", buvid3);
    return cookie;
}

Response get_json(std::string_view url,
                  const std::map<std::string, std::string>& query,
                  const std::map<std::string, std::string>& headers) {
    ix::HttpClient client;
    auto args = client.createRequest();
    args->extraHeaders = to_ix_headers(headers);
    args->connectTimeout = 10;
    args->transferTimeout = 10;

    const auto response = client.get(append_query(url, query), args);
    return Response{response->statusCode, response->body};
}

Response post_form(std::string_view url,
                   const std::map<std::string, std::string>& form,
                   const std::map<std::string, std::string>& headers) {
    ix::HttpClient client;
    auto args = client.createRequest();
    args->extraHeaders = to_ix_headers(headers);
    args->extraHeaders["Content-Type"] = "application/x-www-form-urlencoded";
    args->connectTimeout = 10;
    args->transferTimeout = 10;

    const auto response = client.post(std::string(url), form_encode(form), args);
    return Response{response->statusCode, response->body};
}

nlohmann::json parse_json_response(const Response& response) {
    if (response.status_code < 200 || response.status_code >= 300) {
        throw std::runtime_error("HTTP request failed with status " + std::to_string(response.status_code));
    }
    return nlohmann::json::parse(response.body);
}

} // namespace bili_live::http
