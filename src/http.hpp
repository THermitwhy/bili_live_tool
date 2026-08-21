#pragma once

#include <map>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace bili_live::http {

struct Response {
    int status_code = 0;
    std::string body;
};

std::string url_encode(std::string_view value);
std::string form_encode(const std::map<std::string, std::string>& values);
std::string cookie_header(const std::string& sessdata, const std::string& bili_jct, const std::string& buvid3);

Response get_json(std::string_view url,
                  const std::map<std::string, std::string>& query,
                  const std::map<std::string, std::string>& headers);

Response post_form(std::string_view url,
                   const std::map<std::string, std::string>& form,
                   const std::map<std::string, std::string>& headers);

nlohmann::json parse_json_response(const Response& response);

} // namespace bili_live::http
