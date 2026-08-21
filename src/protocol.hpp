#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace bili_live::protocol {

enum class Operation : std::uint32_t {
    heartbeat = 2,
    heartbeat_reply = 3,
    send_msg_reply = 5,
    auth = 7,
    auth_reply = 8,
};

enum class ProtoVersion : std::uint16_t {
    normal = 0,
    heartbeat = 1,
    zlib = 2,
    brotli = 3,
};

struct Header {
    std::uint32_t packet_len = 0;
    std::uint16_t header_len = 16;
    std::uint16_t version = 0;
    std::uint32_t operation = 0;
    std::uint32_t sequence = 1;
};

std::string make_packet(const nlohmann::json& body, Operation operation);
std::vector<nlohmann::json> parse_message(std::span<const std::uint8_t> data, std::uint32_t* heartbeat_online);

} // namespace bili_live::protocol
