#include "protocol.hpp"

#include <array>
#include <cstring>
#include <stdexcept>

#include <zlib.h>

namespace bili_live::protocol {
namespace {

constexpr std::size_t kHeaderSize = 16;

std::uint16_t read_u16(std::span<const std::uint8_t> data, std::size_t offset) {
    return static_cast<std::uint16_t>((data[offset] << 8U) | data[offset + 1]);
}

std::uint32_t read_u32(std::span<const std::uint8_t> data, std::size_t offset) {
    return (static_cast<std::uint32_t>(data[offset]) << 24U) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 16U) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 8U) |
           static_cast<std::uint32_t>(data[offset + 3]);
}

void append_u16(std::string& out, std::uint16_t value) {
    out.push_back(static_cast<char>((value >> 8U) & 0xffU));
    out.push_back(static_cast<char>(value & 0xffU));
}

void append_u32(std::string& out, std::uint32_t value) {
    out.push_back(static_cast<char>((value >> 24U) & 0xffU));
    out.push_back(static_cast<char>((value >> 16U) & 0xffU));
    out.push_back(static_cast<char>((value >> 8U) & 0xffU));
    out.push_back(static_cast<char>(value & 0xffU));
}

std::vector<std::uint8_t> inflate_zlib(std::span<const std::uint8_t> input) {
    z_stream stream{};
    stream.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(input.data()));
    stream.avail_in = static_cast<uInt>(input.size());

    if (inflateInit(&stream) != Z_OK) {
        throw std::runtime_error("zlib inflateInit failed");
    }

    std::vector<std::uint8_t> output;
    std::array<std::uint8_t, 16384> buffer{};
    int ret = Z_OK;
    while (ret == Z_OK) {
        stream.next_out = buffer.data();
        stream.avail_out = static_cast<uInt>(buffer.size());
        ret = inflate(&stream, Z_NO_FLUSH);
        const auto produced = buffer.size() - stream.avail_out;
        output.insert(output.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(produced));
    }

    inflateEnd(&stream);
    if (ret != Z_STREAM_END) {
        throw std::runtime_error("zlib inflate failed");
    }
    return output;
}

void parse_into(std::span<const std::uint8_t> data, std::vector<nlohmann::json>& out, std::uint32_t* heartbeat_online) {
    std::size_t offset = 0;
    while (offset + kHeaderSize <= data.size()) {
        Header h;
        h.packet_len = read_u32(data, offset);
        h.header_len = read_u16(data, offset + 4);
        h.version = read_u16(data, offset + 6);
        h.operation = read_u32(data, offset + 8);
        h.sequence = read_u32(data, offset + 12);

        if (h.packet_len < h.header_len || offset + h.packet_len > data.size()) {
            throw std::runtime_error("invalid websocket packet header");
        }

        auto body = data.subspan(offset + h.header_len, h.packet_len - h.header_len);
        const auto op = static_cast<Operation>(h.operation);
        const auto version = static_cast<ProtoVersion>(h.version);

        if (op == Operation::heartbeat_reply) {
            if (body.size() >= 4 && heartbeat_online != nullptr) {
                *heartbeat_online = read_u32(body, 0);
            }
        } else if (op == Operation::send_msg_reply) {
            if (version == ProtoVersion::normal) {
                if (!body.empty()) {
                    out.push_back(nlohmann::json::parse(reinterpret_cast<const char*>(body.data()),
                                                        reinterpret_cast<const char*>(body.data() + body.size())));
                }
            } else if (version == ProtoVersion::zlib) {
                auto inflated = inflate_zlib(body);
                parse_into(inflated, out, heartbeat_online);
            } else if (version == ProtoVersion::brotli) {
                throw std::runtime_error("brotli packets are not supported; use protover=2");
            }
        } else if (op == Operation::auth_reply) {
            if (!body.empty()) {
                out.push_back(nlohmann::json::parse(reinterpret_cast<const char*>(body.data()),
                                                    reinterpret_cast<const char*>(body.data() + body.size())));
            }
        }

        offset += h.packet_len;
    }
}

} // namespace

std::string make_packet(const nlohmann::json& body, Operation operation) {
    const auto payload = body.dump();
    std::string packet;
    packet.reserve(kHeaderSize + payload.size());
    append_u32(packet, static_cast<std::uint32_t>(kHeaderSize + payload.size()));
    append_u16(packet, static_cast<std::uint16_t>(kHeaderSize));
    append_u16(packet, 1);
    append_u32(packet, static_cast<std::uint32_t>(operation));
    append_u32(packet, 1);
    packet.append(payload);
    return packet;
}

std::vector<nlohmann::json> parse_message(std::span<const std::uint8_t> data, std::uint32_t* heartbeat_online) {
    std::vector<nlohmann::json> commands;
    parse_into(data, commands, heartbeat_online);
    return commands;
}

} // namespace bili_live::protocol
