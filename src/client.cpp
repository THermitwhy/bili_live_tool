#include "bili_live.hpp"

#include "http.hpp"
#include "protocol.hpp"
#include "wbi.hpp"

#include <condition_variable>
#include <exception>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <utility>

#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>

namespace bili_live {
namespace {

constexpr auto kRoomInfoUrl = "https://api.live.bilibili.com/room/v1/Room/get_info";
constexpr auto kDanmakuInfoUrl = "https://api.live.bilibili.com/xlive/web-room/v1/index/getDanmuInfo";
constexpr auto kSendDanmakuUrl = "https://api.live.bilibili.com/msg/send";
constexpr auto kSendLikeUrl = "https://api.live.bilibili.com/xlive/app-ucenter/v1/like_info_v3/like/likeReportV3";
constexpr auto kNavUrl = "https://api.bilibili.com/x/web-interface/nav";

std::once_flag g_ix_init_once;

std::uint64_t json_u64(const nlohmann::json& value, std::uint64_t fallback = 0) {
    if (value.is_number_unsigned()) {
        return value.get<std::uint64_t>();
    }
    if (value.is_number_integer()) {
        return static_cast<std::uint64_t>(value.get<std::int64_t>());
    }
    if (value.is_string()) {
        try {
            return std::stoull(value.get<std::string>());
        } catch (...) {
            return fallback;
        }
    }
    return fallback;
}

int json_int(const nlohmann::json& value, int fallback = 0) {
    if (value.is_number_integer()) {
        return value.get<int>();
    }
    if (value.is_string()) {
        try {
            return std::stoi(value.get<std::string>());
        } catch (...) {
            return fallback;
        }
    }
    return fallback;
}

std::string ws_error_message(const ix::WebSocketErrorInfo& info) {
    std::ostringstream stream;
    stream << "websocket error";
    if (!info.reason.empty()) {
        stream << ": " << info.reason;
    }
    if (info.http_status != 0) {
        stream << " http_status=" << info.http_status;
    }
    if (info.retries != 0) {
        stream << " retries=" << info.retries;
    }
    if (info.decompressionError) {
        stream << " decompression_error=true";
    }
    return stream.str();
}

std::string ws_close_message(const ix::WebSocketCloseInfo& info) {
    std::ostringstream stream;
    stream << "websocket closed code=" << info.code;
    if (!info.reason.empty()) {
        stream << " reason=" << info.reason;
    }
    stream << " remote=" << (info.remote ? "true" : "false");
    return stream.str();
}

std::string json_string(const nlohmann::json& value) {
    if (value.is_string()) {
        return value.get<std::string>();
    }
    if (value.is_number_integer() || value.is_number_unsigned()) {
        return std::to_string(json_u64(value));
    }
    return {};
}

std::string command_name(const nlohmann::json& command) {
    auto cmd = command.value("cmd", std::string{});
    const auto colon = cmd.find(':');
    if (colon != std::string::npos) {
        cmd.resize(colon);
    }
    return cmd;
}

} // namespace

LiveClient::LiveClient(ClientOptions options) : options_(std::move(options)) {
    room_.requested_room_id = options_.room_id;
    std::call_once(g_ix_init_once, [] { ix::initNetSystem(); });
}

LiveClient::~LiveClient() {
    stop();
}

bool LiveClient::init_room() {
    if (options_.room_id == 0) {
        emit_error("room_id must not be zero");
        return false;
    }
    auto headers = base_headers();
    init_uid(headers);
    bool ok = init_room_id(headers);
    ok = init_host_servers(headers) && ok;
    if (room_.room_id == 0) {
        room_.room_id = options_.room_id;
    }
    if (room_.hosts.empty()) {
        room_.hosts.push_back(HostServer{.host = "broadcastlv.chat.bilibili.com"});
    }
    return ok;
}

void LiveClient::set_handler(std::shared_ptr<Handler> handler) {
    std::lock_guard lock(handler_mutex_);
    handler_ = std::move(handler);
}

void LiveClient::set_login_credentials(LoginCredentials credentials) {
    options_.sessdata = std::move(credentials.sessdata);
    options_.bili_jct = std::move(credentials.bili_jct);
    options_.buvid3 = std::move(credentials.buvid3);
    if (credentials.uid != 0) {
        options_.uid = credentials.uid;
    }
}

LoginResult LiveClient::login(LoginCredentials credentials) {
    set_login_credentials(std::move(credentials));

    LoginResult result;
    if (options_.sessdata.empty()) {
        result.message = "SESSDATA is required";
        return result;
    }

    try {
        const auto response = http::get_json(kNavUrl, {}, base_headers());
        result.raw = http::parse_json_response(response);
        result.code = result.raw.value("code", -1);
        result.message = result.raw.value("message", std::string{});
        result.success = result.code == 0;

        if (!result.success) {
            return result;
        }

        const auto& data = result.raw.at("data");
        result.is_logged_in = data.value("isLogin", false);
        if (data.contains("mid")) {
            result.uid = json_u64(data.at("mid"));
        }
        if (result.is_logged_in && result.uid != 0) {
            options_.uid = result.uid;
        } else if (!result.is_logged_in) {
            result.message = "not logged in";
        }
    } catch (const std::exception& e) {
        result.message = e.what();
    }

    return result;
}

void LiveClient::start() {
    if (options_.room_id == 0 && room_.room_id == 0) {
        emit_error("room_id must not be zero");
        return;
    }
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) {
        return;
    }
    if (room_.room_id == 0 || room_.hosts.empty()) {
        if (!init_room()) {
            running_.store(false);
            return;
        }
    }
    connect_ws(0);
    heartbeat_thread_ = std::thread([this] { heartbeat_loop(); });
}

void LiveClient::stop() {
    bool expected = true;
    if (!running_.compare_exchange_strong(expected, false)) {
        return;
    }
    if (websocket_) {
        websocket_->stop();
    }
    heartbeat_cv_.notify_all();
    if (heartbeat_thread_.joinable()) {
        heartbeat_thread_.join();
    }
    emit_stopped();
}

bool LiveClient::running() const noexcept {
    return running_.load();
}

const RoomInfo& LiveClient::room_info() const noexcept {
    return room_;
}

SendDanmakuResult LiveClient::send_danmaku(std::string_view message, int color, int fontsize) {
    SendDanmakuResult result;
    if (options_.sessdata.empty() || options_.bili_jct.empty()) {
        result.message = "SESSDATA and bili_jct are required to send danmaku";
        return result;
    }
    if (room_.room_id == 0) {
        if (!init_room()) {
            result.message = "room_id must not be zero";
            return result;
        }
    }

    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::map<std::string, std::string> form{
        {"bubble", "0"},
        {"msg", std::string(message)},
        {"color", std::to_string(color)},
        {"mode", "1"},
        {"fontsize", std::to_string(fontsize)},
        {"rnd", std::to_string(now)},
        {"roomid", std::to_string(room_.room_id)},
        {"csrf", options_.bili_jct},
        {"csrf_token", options_.bili_jct},
    };

    auto headers = base_headers();
    headers["Origin"] = "https://live.bilibili.com";
    headers["Referer"] = "https://live.bilibili.com/" + std::to_string(room_.room_id);

    try {
        const auto response = http::post_form(kSendDanmakuUrl, form, headers);
        result.raw = http::parse_json_response(response);
        result.code = result.raw.value("code", -1);
        result.message = result.raw.value("message", std::string{});
        result.success = result.code == 0;
    } catch (const std::exception& e) {
        result.message = e.what();
    }
    return result;
}

SendLikeResult LiveClient::send_like(int click_time) {
    SendLikeResult result;
    if (options_.sessdata.empty() || options_.bili_jct.empty()) {
        result.message = "SESSDATA and bili_jct are required to send like";
        return result;
    }
    if (click_time <= 0) {
        result.message = "click_time must be positive";
        return result;
    }
    if (room_.room_id == 0 || room_.owner_uid == 0 || options_.uid == 0) {
        if (!init_room()) {
            result.message = "room_id must not be zero";
            return result;
        }
    }
    if (options_.uid == 0) {
        result.message = "uid is required to send like";
        return result;
    }
    if (room_.owner_uid == 0) {
        result.message = "anchor_id is required to send like";
        return result;
    }

    auto headers = base_headers();
    headers["Origin"] = "https://live.bilibili.com";
    headers["Referer"] = "https://live.bilibili.com/" + std::to_string(room_.room_id);

    try {
        WbiSigner signer;
        signer.refresh(headers);
        const auto query = signer.sign({
            {"click_time", std::to_string(click_time)},
            {"room_id", std::to_string(room_.room_id)},
            {"uid", std::to_string(options_.uid)},
            {"anchor_id", std::to_string(room_.owner_uid)},
            {"web_location", "444.8"},
            {"csrf", options_.bili_jct},
            {"csrf_token", options_.bili_jct},
            {"visit_id", ""},
        });
        const auto url = std::string(kSendLikeUrl) + "?" + http::form_encode(query);
        const auto response = http::post_form(url, {}, headers);
        result.raw = http::parse_json_response(response);
        result.code = result.raw.value("code", -1);
        result.message = result.raw.value("message", std::string{});
        result.success = result.code == 0;
    } catch (const std::exception& e) {
        result.message = e.what();
    }
    return result;
}

std::map<std::string, std::string> LiveClient::base_headers() const {
    std::map<std::string, std::string> headers{{"User-Agent", options_.user_agent}};
    const auto cookie = http::cookie_header(options_.sessdata, options_.bili_jct, options_.buvid3);
    if (!cookie.empty()) {
        headers["Cookie"] = cookie;
    }
    return headers;
}

void LiveClient::init_uid(const std::map<std::string, std::string>& headers) {
    if (options_.uid != 0 || options_.sessdata.empty()) {
        return;
    }

    try {
        const auto response = http::get_json(kNavUrl, {}, headers);
        const auto json = http::parse_json_response(response);
        if (json.value("code", -1) != 0) {
            return;
        }

        const auto& data = json.at("data");
        if (data.value("isLogin", false) && data.contains("mid")) {
            options_.uid = json_u64(data.at("mid"));
        }
    } catch (...) {
    }
}

bool LiveClient::init_room_id(const std::map<std::string, std::string>& headers) {
    try {
        const auto response = http::get_json(kRoomInfoUrl, {{"room_id", std::to_string(options_.room_id)}}, headers);
        const auto json = http::parse_json_response(response);
        if (json.value("code", -1) != 0) {
            emit_error("get_info failed: " + json.value("message", std::string{}));
            return false;
        }
        const auto& data = json.at("data");
        room_.room_id = json_u64(data.at("room_id"));
        room_.owner_uid = json_u64(data.at("uid"));
        return true;
    } catch (const std::exception& e) {
        emit_error(e.what());
        return false;
    }
}

bool LiveClient::init_host_servers(const std::map<std::string, std::string>& headers) {
    try {
        WbiSigner signer;
        signer.refresh(headers);
        auto query = signer.sign({{"id", std::to_string(room_.room_id ? room_.room_id : options_.room_id)}, {"type", "0"}});
        const auto response = http::get_json(kDanmakuInfoUrl, query, headers);
        const auto json = http::parse_json_response(response);
        if (json.value("code", -1) != 0) {
            emit_error("getDanmuInfo failed: " + json.value("message", std::string{}));
            return false;
        }

        const auto& data = json.at("data");
        room_.token = data.value("token", std::string{});
        room_.hosts.clear();
        for (const auto& item : data.at("host_list")) {
            HostServer server;
            server.host = item.value("host", std::string{});
            server.port = item.value("port", 2243);
            server.ws_port = item.value("ws_port", 2244);
            server.wss_port = item.value("wss_port", 443);
            if (!server.host.empty()) {
                room_.hosts.push_back(std::move(server));
            }
        }
        return !room_.hosts.empty();
    } catch (const std::exception& e) {
        emit_error(e.what());
        return false;
    }
}

std::pair<std::string, std::size_t> LiveClient::make_ws_url(std::size_t candidate_index) const {
    if (room_.hosts.empty()) {
        return {{}, candidate_index};
    }
    const auto host_index = (candidate_index / 2) % room_.hosts.size();
    const auto& host = room_.hosts[host_index];
    const int port = (candidate_index % 2 == 0 || host.wss_port == 443) ? host.wss_port : 443;
    return {"wss://" + host.host + ":" + std::to_string(port) + "/sub", candidate_index};
}

void LiveClient::connect_ws(std::size_t candidate_index) {
    const auto [url, effective_index] = make_ws_url(candidate_index);
    if (url.empty()) {
        return;
    }

    std::lock_guard lock(websocket_mutex_);
    if (websocket_) {
        websocket_->stop();
    }
    websocket_ = std::make_unique<ix::WebSocket>();
    websocket_connected_.store(false);
    emit_status("connecting " + url);
    websocket_->setUrl(url);
    websocket_->disableAutomaticReconnection();
    websocket_->setExtraHeaders({
        {"User-Agent", options_.user_agent},
        {"Origin", "https://live.bilibili.com"},
        {"Cache-Control", "no-cache"},
        {"Pragma", "no-cache"},
        {"Accept-Language", "zh-CN,zh;q=0.9"},
        {"Accept-Encoding", "gzip, deflate, br, zstd"},
    });
    websocket_->setOnMessageCallback([this, effective_index](const ix::WebSocketMessagePtr& msg) {
        if (msg->type == ix::WebSocketMessageType::Open) {
            websocket_connected_.store(true);
            emit_status("websocket open");
            send_auth();
        } else if (msg->type == ix::WebSocketMessageType::Message) {
            handle_binary_message(msg->str);
        } else if (msg->type == ix::WebSocketMessageType::Error) {
            emit_error(ws_error_message(msg->errorInfo));
            schedule_reconnect(effective_index + 1);
        } else if (msg->type == ix::WebSocketMessageType::Close) {
            emit_status(ws_close_message(msg->closeInfo));
            if (running_.load()) {
                schedule_reconnect(effective_index + 1);
            }
        }
    });
    websocket_->start();
}

void LiveClient::schedule_reconnect(std::size_t next_candidate_index) {
    if (!running_.load() || !options_.auto_reconnect) {
        return;
    }
    bool expected = false;
    if (!reconnect_scheduled_.compare_exchange_strong(expected, true)) {
        return;
    }
    std::thread([this, next_candidate_index] {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (running_.load()) {
            connect_ws(next_candidate_index);
        }
        reconnect_scheduled_.store(false);
    }).detach();
}

void LiveClient::send_auth() {
    nlohmann::json auth{
        {"uid", options_.uid},
        {"roomid", room_.room_id},
        {"protover", 2},
        {"platform", "web"},
        {"type", 2},
        {"buvid", options_.buvid3},
    };
    if (!room_.token.empty()) {
        auth["key"] = room_.token;
    }
    websocket_->sendBinary(protocol::make_packet(auth, protocol::Operation::auth));
}

void LiveClient::send_heartbeat() {
    if (websocket_) {
        websocket_->sendBinary(protocol::make_packet(nlohmann::json::object(), protocol::Operation::heartbeat));
    }
}

void LiveClient::heartbeat_loop() {
    std::unique_lock lock(heartbeat_mutex_);
    while (running_.load()) {
        if (heartbeat_cv_.wait_for(lock, options_.heartbeat_interval, [this] { return !running_.load(); })) {
            break;
        }
        send_heartbeat();
    }
}

void LiveClient::handle_binary_message(const std::string& bytes) {
    try {
        std::uint32_t online = 0;
        const auto* ptr = reinterpret_cast<const std::uint8_t*>(bytes.data());
        const auto commands = protocol::parse_message(std::span<const std::uint8_t>{ptr, bytes.size()}, &online);
        if (online != 0) {
            emit_heartbeat(HeartbeatEvent{online});
        }
        for (const auto& command : commands) {
            handle_command(command);
        }
    } catch (const std::exception& e) {
        emit_error(e.what());
    }
}

void LiveClient::handle_command(const nlohmann::json& command) {
    if (command.contains("code") && !command.contains("cmd")) {
        if (command.value("code", -1) != 0) {
            emit_error("auth failed: " + command.dump());
        } else {
            emit_status("auth ok");
            send_heartbeat();
        }
        return;
    }

    const auto cmd = command_name(command);
    if (cmd == "DANMU_MSG" || cmd == "DANMU_MSG_MIRROR") {
        emit_danmaku(parse_danmaku(command));
    } else if (cmd == "SEND_GIFT") {
        emit_gift(parse_gift(command));
    } else if (cmd == "INTERACT_WORD") {
        emit_enter_room(parse_interact_word(command));
    } else if (cmd == "SUPER_CHAT_MESSAGE") {
        emit_super_chat(parse_super_chat(command));
    } else if (!cmd.empty()) {
        emit_unknown(UnknownCommandEvent{cmd, command});
    }
}

DanmakuEvent LiveClient::parse_danmaku(const nlohmann::json& command) const {
    DanmakuEvent event;
    event.raw = command;
    const auto& info = command.at("info");
    event.message = json_string(info.at(1));
    event.uid = json_u64(info.at(2).at(0));
    event.username = json_string(info.at(2).at(1));
    if (info.size() > 3 && info.at(3).is_array() && !info.at(3).empty()) {
        event.medal_level = json_int(info.at(3).at(0));
        event.medal_name = json_string(info.at(3).at(1));
    }
    return event;
}

GiftEvent LiveClient::parse_gift(const nlohmann::json& command) const {
    GiftEvent event;
    event.raw = command;
    const auto& data = command.at("data");
    event.uid = json_u64(data.value("uid", 0));
    event.username = data.value("uname", std::string{});
    event.gift_name = data.value("giftName", std::string{});
    event.count = data.value("num", 0);
    event.price = data.value("price", 0);
    return event;
}

EnterRoomEvent LiveClient::parse_interact_word(const nlohmann::json& command) const {
    EnterRoomEvent event;
    event.raw = command;
    const auto& data = command.at("data");
    event.uid = json_u64(data.value("uid", 0));
    event.username = data.value("uname", std::string{});
    event.type = data.value("msg_type", 0);
    return event;
}

SuperChatEvent LiveClient::parse_super_chat(const nlohmann::json& command) const {
    SuperChatEvent event;
    event.raw = command;
    const auto& data = command.at("data");
    event.uid = json_u64(data.value("uid", 0));
    event.username = data.value("user_info", nlohmann::json::object()).value("uname", std::string{});
    event.message = data.value("message", std::string{});
    event.price = data.value("price", 0);
    return event;
}

std::shared_ptr<Handler> LiveClient::handler_snapshot() {
    std::lock_guard lock(handler_mutex_);
    return handler_;
}

void LiveClient::emit_heartbeat(const HeartbeatEvent& event) {
    if (auto handler = handler_snapshot()) {
        handler->on_heartbeat(event);
    }
}

void LiveClient::emit_danmaku(const DanmakuEvent& event) {
    if (auto handler = handler_snapshot()) {
        handler->on_danmaku(event);
    }
}

void LiveClient::emit_gift(const GiftEvent& event) {
    if (auto handler = handler_snapshot()) {
        handler->on_gift(event);
    }
}

void LiveClient::emit_enter_room(const EnterRoomEvent& event) {
    if (auto handler = handler_snapshot()) {
        handler->on_enter_room(event);
    }
}

void LiveClient::emit_super_chat(const SuperChatEvent& event) {
    if (auto handler = handler_snapshot()) {
        handler->on_super_chat(event);
    }
}

void LiveClient::emit_unknown(const UnknownCommandEvent& event) {
    if (auto handler = handler_snapshot()) {
        handler->on_unknown_command(event);
    }
}

void LiveClient::emit_status(std::string_view message) {
    if (auto handler = handler_snapshot()) {
        handler->on_status(message);
    }
}

void LiveClient::emit_error(std::string_view message) {
    if (auto handler = handler_snapshot()) {
        handler->on_error(message);
    }
}

void LiveClient::emit_stopped() {
    if (auto handler = handler_snapshot()) {
        handler->on_stopped();
    }
}

} // namespace bili_live
