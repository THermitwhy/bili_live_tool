#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace ix {
class WebSocket;
}

namespace bili_live {

struct HostServer {
    std::string host;
    int port = 2243;
    int ws_port = 2244;
    int wss_port = 443;
};

struct RoomInfo {
    std::uint64_t requested_room_id = 0;
    std::uint64_t room_id = 0;
    std::uint64_t owner_uid = 0;
    std::vector<HostServer> hosts;
    std::string token;
};

struct ClientOptions {
    std::uint64_t room_id = 0;
    std::uint64_t uid = 0;
    std::string sessdata;
    std::string bili_jct;
    std::string buvid3;
    std::string user_agent =
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        "(KHTML, like Gecko) Chrome/126.0 Safari/537.36";
    std::chrono::seconds heartbeat_interval{30};
    bool auto_reconnect = true;
};

struct LoginCredentials {
    std::string sessdata;
    std::string bili_jct;
    std::string buvid3;
    std::uint64_t uid = 0;
};

struct LoginResult {
    bool success = false;
    bool is_logged_in = false;
    std::uint64_t uid = 0;
    int code = 0;
    std::string message;
    nlohmann::json raw;
};

struct HeartbeatEvent {
    std::uint32_t online = 0;
};

struct DanmakuEvent {
    std::uint64_t uid = 0;
    std::string username;
    std::string message;
    int medal_level = 0;
    std::string medal_name;
    nlohmann::json raw;
};

struct GiftEvent {
    std::uint64_t uid = 0;
    std::string username;
    std::string gift_name;
    int count = 0;
    int price = 0;
    nlohmann::json raw;
};

struct EnterRoomEvent {
    std::uint64_t uid = 0;
    std::string username;
    int type = 0;
    nlohmann::json raw;
};

struct SuperChatEvent {
    std::uint64_t uid = 0;
    std::string username;
    std::string message;
    int price = 0;
    nlohmann::json raw;
};

struct UnknownCommandEvent {
    std::string command;
    nlohmann::json raw;
};

struct SendDanmakuResult {
    bool success = false;
    int code = 0;
    std::string message;
    nlohmann::json raw;
};

struct SendLikeResult {
    bool success = false;
    int code = 0;
    std::string message;
    nlohmann::json raw;
};

struct HandlerCallbacks {
    std::function<void(const HeartbeatEvent&)> on_heartbeat;
    std::function<void(const DanmakuEvent&)> on_danmaku;
    std::function<void(const GiftEvent&)> on_gift;
    std::function<void(const EnterRoomEvent&)> on_enter_room;
    std::function<void(const SuperChatEvent&)> on_super_chat;
    std::function<void(const UnknownCommandEvent&)> on_unknown_command;
    std::function<void(std::string_view)> on_status;
    std::function<void(std::string_view)> on_error;
    std::function<void()> on_stopped;
};

class Handler {
public:
    Handler();
    Handler(std::ostream& out, std::ostream& err);
    explicit Handler(HandlerCallbacks callbacks);

    void on_heartbeat(const HeartbeatEvent& event);
    void on_danmaku(const DanmakuEvent& event);
    void on_gift(const GiftEvent& event);
    void on_enter_room(const EnterRoomEvent& event);
    void on_super_chat(const SuperChatEvent& event);
    void on_unknown_command(const UnknownCommandEvent& event);
    void on_status(std::string_view message);
    void on_error(std::string_view message);
    void on_stopped();

private:
    std::ostream* out_;
    std::ostream* err_;
    HandlerCallbacks callbacks_;
};

class LiveClient {
public:
    explicit LiveClient(ClientOptions options);
    ~LiveClient();

    LiveClient(const LiveClient&) = delete;
    LiveClient& operator=(const LiveClient&) = delete;

    bool init_room();
    void start();
    void stop();

    [[nodiscard]] bool running() const noexcept;
    [[nodiscard]] const RoomInfo& room_info() const noexcept;

    void set_handler(std::shared_ptr<Handler> handler);

    LoginResult login(LoginCredentials credentials);
    void set_login_credentials(LoginCredentials credentials);

    SendDanmakuResult send_danmaku(std::string_view message, int color = 16777215, int fontsize = 25);
    SendLikeResult send_like(int click_time = 1);

private:
    std::map<std::string, std::string> base_headers() const;
    void init_uid(const std::map<std::string, std::string>& headers);
    bool init_room_id(const std::map<std::string, std::string>& headers);
    bool init_host_servers(const std::map<std::string, std::string>& headers);
    [[nodiscard]] std::pair<std::string, std::size_t> make_ws_url(std::size_t candidate_index) const;
    void connect_ws(std::size_t candidate_index);
    void schedule_reconnect(std::size_t next_candidate_index);
    void send_auth();
    void send_heartbeat();
    void heartbeat_loop();
    void handle_binary_message(const std::string& bytes);
    void handle_command(const nlohmann::json& command);
    [[nodiscard]] DanmakuEvent parse_danmaku(const nlohmann::json& command) const;
    [[nodiscard]] GiftEvent parse_gift(const nlohmann::json& command) const;
    [[nodiscard]] EnterRoomEvent parse_interact_word(const nlohmann::json& command) const;
    [[nodiscard]] SuperChatEvent parse_super_chat(const nlohmann::json& command) const;
    std::shared_ptr<Handler> handler_snapshot();
    void emit_heartbeat(const HeartbeatEvent& event);
    void emit_danmaku(const DanmakuEvent& event);
    void emit_gift(const GiftEvent& event);
    void emit_enter_room(const EnterRoomEvent& event);
    void emit_super_chat(const SuperChatEvent& event);
    void emit_unknown(const UnknownCommandEvent& event);
    void emit_status(std::string_view message);
    void emit_error(std::string_view message);
    void emit_stopped();

    ClientOptions options_;
    RoomInfo room_;
    std::unique_ptr<ix::WebSocket> websocket_;
    std::mutex websocket_mutex_;
    std::atomic_bool websocket_connected_{false};
    std::atomic_bool reconnect_scheduled_{false};
    std::atomic_bool running_{false};
    std::thread heartbeat_thread_;
    std::mutex heartbeat_mutex_;
    std::condition_variable heartbeat_cv_;
    std::mutex handler_mutex_;
    std::shared_ptr<Handler> handler_;
};

} // namespace bili_live
