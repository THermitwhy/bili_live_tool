#include "wbi.hpp"

#include "http.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <vector>

namespace bili_live {
namespace {

constexpr std::array<int, 32> kWbiKeyIndexTable{
    46, 47, 18, 2, 53, 8, 23, 32, 15, 50, 10, 31, 58, 3, 45, 35,
    27, 43, 5, 49, 33, 9, 42, 19, 29, 28, 14, 39, 12, 38, 41, 13,
};

std::string basename_without_extension(const std::string& url) {
    const auto slash = url.find_last_of('/');
    const auto start = slash == std::string::npos ? 0 : slash + 1;
    const auto dot = url.find('.', start);
    return url.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
}

std::string md5_hex(const std::string& input) {
    auto left_rotate = [](std::uint32_t x, std::uint32_t c) {
        return (x << c) | (x >> (32U - c));
    };

    static constexpr std::array<std::uint32_t, 64> s{
        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
        5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
    };
    static constexpr std::array<std::uint32_t, 64> k{
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
    };

    std::vector<std::uint8_t> msg(input.begin(), input.end());
    const auto bit_len = static_cast<std::uint64_t>(msg.size()) * 8U;
    msg.push_back(0x80);
    while ((msg.size() % 64) != 56) {
        msg.push_back(0);
    }
    for (int i = 0; i < 8; ++i) {
        msg.push_back(static_cast<std::uint8_t>((bit_len >> (8U * i)) & 0xffU));
    }

    std::uint32_t a0 = 0x67452301;
    std::uint32_t b0 = 0xefcdab89;
    std::uint32_t c0 = 0x98badcfe;
    std::uint32_t d0 = 0x10325476;

    for (std::size_t offset = 0; offset < msg.size(); offset += 64) {
        std::array<std::uint32_t, 16> m{};
        for (std::size_t i = 0; i < 16; ++i) {
            m[i] = static_cast<std::uint32_t>(msg[offset + i * 4]) |
                   (static_cast<std::uint32_t>(msg[offset + i * 4 + 1]) << 8U) |
                   (static_cast<std::uint32_t>(msg[offset + i * 4 + 2]) << 16U) |
                   (static_cast<std::uint32_t>(msg[offset + i * 4 + 3]) << 24U);
        }

        std::uint32_t a = a0;
        std::uint32_t b = b0;
        std::uint32_t c = c0;
        std::uint32_t d = d0;
        for (std::uint32_t i = 0; i < 64; ++i) {
            std::uint32_t f = 0;
            std::uint32_t g = 0;
            if (i < 16) {
                f = (b & c) | ((~b) & d);
                g = i;
            } else if (i < 32) {
                f = (d & b) | ((~d) & c);
                g = (5U * i + 1U) % 16U;
            } else if (i < 48) {
                f = b ^ c ^ d;
                g = (3U * i + 5U) % 16U;
            } else {
                f = c ^ (b | (~d));
                g = (7U * i) % 16U;
            }
            const auto temp = d;
            d = c;
            c = b;
            b = b + left_rotate(a + f + k[i] + m[g], s[i]);
            a = temp;
        }
        a0 += a;
        b0 += b;
        c0 += c;
        d0 += d;
    }

    std::ostringstream out;
    out << std::hex << std::setfill('0');
    for (const auto word : {a0, b0, c0, d0}) {
        for (int i = 0; i < 4; ++i) {
            out << std::setw(2) << static_cast<int>((word >> (8U * i)) & 0xffU);
        }
    }
    return out.str();
}

} // namespace

bool WbiSigner::refresh(const std::map<std::string, std::string>& headers) {
    try {
        const auto response = http::get_json("https://api.bilibili.com/x/web-interface/nav", {}, headers);
        const auto json = http::parse_json_response(response);
        const auto img_key = basename_without_extension(json.at("data").at("wbi_img").at("img_url").get<std::string>());
        const auto sub_key = basename_without_extension(json.at("data").at("wbi_img").at("sub_url").get<std::string>());
        const auto shuffled = img_key + sub_key;

        std::string key;
        for (const auto index : kWbiKeyIndexTable) {
            if (index >= 0 && static_cast<std::size_t>(index) < shuffled.size()) {
                key.push_back(shuffled[static_cast<std::size_t>(index)]);
            }
        }
        key_ = std::move(key);
        return !key_.empty();
    } catch (...) {
        key_.clear();
        return false;
    }
}

std::map<std::string, std::string> WbiSigner::sign(std::map<std::string, std::string> params) const {
    if (key_.empty()) {
        return params;
    }

    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    params["wts"] = std::to_string(now);

    std::map<std::string, std::string> filtered;
    for (auto [key, value] : params) {
        value.erase(std::remove_if(value.begin(), value.end(), [](char ch) {
            return ch == '!' || ch == '\'' || ch == '(' || ch == ')' || ch == '*';
        }), value.end());
        filtered.emplace(std::move(key), std::move(value));
    }

    const auto signed_text = http::form_encode(filtered) + key_;
    params["w_rid"] = md5_hex(signed_text);
    return params;
}

} // namespace bili_live
