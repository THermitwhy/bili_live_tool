#include "bili_live_c.h"

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

static std::atomic_bool g_running{true};
static bili_live_client* g_client = nullptr;

static std::string to_console(std::string_view utf8);
static std::string arg_to_utf8(const char* value);

struct LoginCredentials {
    std::string sessdata;
    std::string bili_jct;
    std::string buvid3;
    std::uint64_t uid = 0;
};

void on_signal(int) {
    g_running.store(false);
}

std::string env_or_empty(const char* name) {
    const auto* value = std::getenv(name);
    return value == nullptr ? std::string{} : std::string{value};
}

std::string trim(std::string_view value) {
    auto begin = value.begin();
    auto end = value.end();
    while (begin != end && static_cast<unsigned char>(*begin) <= ' ') {
        ++begin;
    }
    while (begin != end && static_cast<unsigned char>(*(end - 1)) <= ' ') {
        --end;
    }
    return std::string(begin, end);
}

void set_cookie_value(LoginCredentials& credentials, std::string_view key, std::string value) {
    if (key == "SESSDATA") {
        credentials.sessdata = std::move(value);
    } else if (key == "bili_jct") {
        credentials.bili_jct = std::move(value);
    } else if (key == "buvid3") {
        credentials.buvid3 = std::move(value);
    } else if (key == "DedeUserID" || key == "BILI_UID") {
        try {
            credentials.uid = std::stoull(value);
        } catch (...) {
            credentials.uid = 0;
        }
    }
}

void parse_cookie_text(std::string_view text, LoginCredentials& credentials) {
    std::size_t begin = 0;
    while (begin < text.size()) {
        const auto end = text.find_first_of(";\r\n", begin);
        const auto part = text.substr(begin, end == std::string_view::npos ? std::string_view::npos : end - begin);
        const auto equals = part.find('=');
        if (equals != std::string_view::npos) {
            const auto key = trim(part.substr(0, equals));
            auto value = trim(part.substr(equals + 1));
            if (!key.empty() && !value.empty()) {
                set_cookie_value(credentials, key, std::move(value));
            }
        }
        if (end == std::string_view::npos) {
            break;
        }
        begin = end + 1;
    }
}

bool has_cookie_file_credentials(const LoginCredentials& credentials) {
    return !credentials.sessdata.empty() && !credentials.bili_jct.empty() && !credentials.buvid3.empty();
}

std::filesystem::path executable_directory(const char* argv0) {
    if (argv0 == nullptr || *argv0 == '\0') {
        return std::filesystem::current_path();
    }

    std::filesystem::path path = arg_to_utf8(argv0);
    if (path.has_parent_path()) {
        return std::filesystem::absolute(path).parent_path();
    }
    return std::filesystem::current_path();
}

LoginCredentials credentials_from_cookie_file(const std::filesystem::path& directory) {
    LoginCredentials credentials;
    std::ifstream file(directory / "cookie.txt", std::ios::binary);
    if (!file) {
        return credentials;
    }

    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    parse_cookie_text(text, credentials);
    if (!has_cookie_file_credentials(credentials)) {
        return {};
    }
    return credentials;
}

LoginCredentials credentials_from_env() {
    LoginCredentials credentials;
    credentials.sessdata = env_or_empty("BILI_SESSDATA");
    credentials.bili_jct = env_or_empty("BILI_JCT");
    credentials.buvid3 = env_or_empty("BILI_BUVID3");
    const auto uid = env_or_empty("BILI_UID");
    if (!uid.empty()) {
        credentials.uid = std::stoull(uid);
    }
    return credentials;
}

bool credentials_from_cookie_or_env(const char* argv0, LoginCredentials& credentials, bool& from_cookie) {
    credentials = credentials_from_cookie_file(executable_directory(argv0));
    if (has_cookie_file_credentials(credentials)) {
        from_cookie = true;
        return true;
    }

    const auto current_directory = std::filesystem::current_path();
    if (current_directory != executable_directory(argv0)) {
        credentials = credentials_from_cookie_file(current_directory);
        if (has_cookie_file_credentials(credentials)) {
            from_cookie = true;
            return true;
        }
    }

    credentials = credentials_from_env();
    from_cookie = false;
    return false;
}

bool has_complete_listen_credentials(const LoginCredentials& credentials) {
    return !credentials.sessdata.empty() && !credentials.bili_jct.empty() && !credentials.buvid3.empty();
}

bool has_complete_send_credentials(const LoginCredentials& credentials) {
    return !credentials.sessdata.empty() && !credentials.bili_jct.empty();
}

bili_live_login_credentials to_c_credentials(const LoginCredentials& credentials) {
    bili_live_login_credentials out{};
    out.sessdata = credentials.sessdata.c_str();
    out.bili_jct = credentials.bili_jct.c_str();
    out.buvid3 = credentials.buvid3.c_str();
    out.uid = credentials.uid;
    return out;
}

void on_heartbeat(uint32_t online, void*) {
    std::cout << "[online] " << online << '\n';
}

void on_danmaku(uint64_t,
                const char* username,
                const char* message,
                int,
                const char*,
                void*) {
    std::cout << "[danmaku] " << to_console(username == nullptr ? "" : username)
              << ": " << to_console(message == nullptr ? "" : message) << '\n';
}

void on_gift(uint64_t, const char* username, const char* gift_name, int count, int, void*) {
    std::cout << "[gift] " << to_console(username == nullptr ? "" : username)
              << " -> " << to_console(gift_name == nullptr ? "" : gift_name)
              << " x" << count << '\n';
}

void on_enter_room(uint64_t uid, const char* username, int, void*) {
    std::cout << "[enter] " << to_console(username == nullptr ? "" : username)
              << " uid=" << uid << '\n';
}

void on_super_chat(uint64_t, const char* username, const char* message, int price, void*) {
    std::cout << "[superchat] " << to_console(username == nullptr ? "" : username)
              << " CNY " << price << ": "
              << to_console(message == nullptr ? "" : message) << '\n';
}

void on_status(const char* message, void*) {
    std::cout << "[status] " << to_console(message == nullptr ? "" : message) << '\n';
}

void on_error(const char* message, void*) {
    std::cerr << "[error] " << to_console(message == nullptr ? "" : message) << '\n';
}

bili_live_callbacks make_callbacks() {
    bili_live_callbacks callbacks{};
    callbacks.on_heartbeat = on_heartbeat;
    callbacks.on_danmaku = on_danmaku;
    callbacks.on_gift = on_gift;
    callbacks.on_enter_room = on_enter_room;
    callbacks.on_super_chat = on_super_chat;
    callbacks.on_status = on_status;
    callbacks.on_error = on_error;
    return callbacks;
}

std::string missing_env_names(const LoginCredentials& credentials, bool require_buvid, bool require_uid) {
    std::string names;
    auto append = [&names](std::string_view name) {
        if (!names.empty()) {
            names.append(", ");
        }
        names.append(name);
    };

    if (credentials.sessdata.empty()) {
        append("BILI_SESSDATA");
    }
    if (credentials.bili_jct.empty()) {
        append("BILI_JCT");
    }
    if (require_buvid && credentials.buvid3.empty()) {
        append("BILI_BUVID3");
    }
    if (require_uid && credentials.uid == 0) {
        append("BILI_UID");
    }
    return names;
}

void print_usage() {
    std::cerr << "Usage:\n"
              << "  bili-live-monitor login [--sessdata <value>] [--bili-jct <value>] [--buvid3 <value>] [--uid <uid>]\n"
              << "  bili-live-monitor --room <room-id>\n"
              << "  bili-live-monitor --room <room-id> --senddanmaku <message>\n"
              << "  bili-live-monitor --room <room-id> sendlike <count>\n"
              << "Optional cookie.txt beside executable or env: BILI_SESSDATA BILI_JCT BILI_BUVID3 BILI_UID\n";
}

bool consume_login_arg(int& index, int argc, char** argv, LoginCredentials& credentials) {
    const std::string name = argv[index] == nullptr ? std::string{} : std::string{argv[index]};
    auto require_value = [&](std::string* out) {
        if (index + 1 >= argc) {
            return false;
        }
        ++index;
        *out = arg_to_utf8(argv[index]);
        return true;
    };

    if (name == "--sessdata") {
        return require_value(&credentials.sessdata);
    }
    if (name == "--bili-jct" || name == "--csrf") {
        return require_value(&credentials.bili_jct);
    }
    if (name == "--buvid3") {
        return require_value(&credentials.buvid3);
    }
    if (name == "--uid") {
        std::string value;
        if (!require_value(&value)) {
            return false;
        }
        credentials.uid = std::stoull(value);
        return true;
    }
    return false;
}

int run_login_command(int argc, char** argv) {
    LoginCredentials credentials;
    bool from_cookie = false;
    credentials_from_cookie_or_env(argv[0], credentials, from_cookie);
    for (int i = 2; i < argc; ++i) {
        if (!consume_login_arg(i, argc, argv, credentials)) {
            print_usage();
            return 2;
        }
    }

    if (credentials.sessdata.empty()) {
        std::cerr << "login failed: SESSDATA is required. Use cookie.txt, --sessdata, or BILI_SESSDATA.\n";
        return 2;
    }

    bili_live_client_options options = bili_live_client_default_options();
    bili_live_client* client = bili_live_client_create(&options);
    if (client == nullptr) {
        std::cerr << "login failed: cannot create client.\n";
        return 1;
    }

    const auto c_credentials = to_c_credentials(credentials);
    const auto login = bili_live_client_login(client, &c_credentials);
    std::cout << "login: success=" << std::boolalpha << (login.success != 0)
              << " logged_in=" << (login.is_logged_in != 0)
              << " uid=" << login.uid
              << " message=" << to_console(login.message) << '\n';
    bili_live_client_destroy(client);
    return login.is_logged_in != 0 ? 0 : 1;
}

#ifdef _WIN32
bool is_valid_utf8(std::string_view text) {
    int remaining = 0;
    for (const unsigned char ch : text) {
        if (remaining == 0) {
            if ((ch >> 7U) == 0) {
                continue;
            }
            if ((ch >> 5U) == 0b110) {
                remaining = 1;
            } else if ((ch >> 4U) == 0b1110) {
                remaining = 2;
            } else if ((ch >> 3U) == 0b11110) {
                remaining = 3;
            } else {
                return false;
            }
        } else {
            if ((ch >> 6U) != 0b10) {
                return false;
            }
            --remaining;
        }
    }
    return remaining == 0;
}

std::string narrow_to_wide_to_codepage(std::string_view value, UINT from_cp, UINT to_cp) {
    if (value.empty()) {
        return {};
    }

    const int wide_size = MultiByteToWideChar(from_cp, MB_ERR_INVALID_CHARS, value.data(),
                                              static_cast<int>(value.size()), nullptr, 0);
    if (wide_size <= 0) {
        return std::string{value};
    }

    std::wstring wide(static_cast<std::size_t>(wide_size), L'\0');
    MultiByteToWideChar(from_cp, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
                        wide.data(), wide_size);

    const int out_size = WideCharToMultiByte(to_cp, 0, wide.data(), wide_size, nullptr, 0, nullptr, nullptr);
    if (out_size <= 0) {
        return std::string{value};
    }

    std::string out(static_cast<std::size_t>(out_size), '\0');
    WideCharToMultiByte(to_cp, 0, wide.data(), wide_size, out.data(), out_size, nullptr, nullptr);
    return out;
}

std::string to_console(std::string_view utf8) {
    const UINT output_cp = GetConsoleOutputCP();
    if (output_cp == CP_UTF8) {
        return std::string{utf8};
    }
    return narrow_to_wide_to_codepage(utf8, CP_UTF8, output_cp);
}

std::string arg_to_utf8(const char* value) {
    if (value == nullptr || *value == '\0') {
        return {};
    }

    std::string arg{value};
    if (is_valid_utf8(arg)) {
        return arg;
    }
    return narrow_to_wide_to_codepage(arg, GetACP(), CP_UTF8);
}

#else
std::string arg_to_utf8(const char* value) {
    return value == nullptr ? std::string{} : std::string{value};
}

std::string to_console(std::string_view utf8) {
    return std::string{utf8};
}
#endif

enum class RoomCommand {
    Listen,
    SendDanmaku,
    SendLike,
};

struct RoomCommandArgs {
    RoomCommand command = RoomCommand::Listen;
    std::uint64_t room_id = 0;
    std::string danmaku_message;
    int like_count = 0;
};

bool parse_u64_option(const char* value, std::uint64_t& out) {
    try {
        const auto text = arg_to_utf8(value);
        std::size_t consumed = 0;
        const auto parsed = std::stoull(text, &consumed);
        if (consumed != text.size() || parsed == 0) {
            return false;
        }
        out = parsed;
        return true;
    } catch (...) {
        return false;
    }
}

bool parse_positive_int_arg(const char* value, int& out) {
    try {
        const auto text = arg_to_utf8(value);
        std::size_t consumed = 0;
        const auto parsed = std::stoi(text, &consumed);
        if (consumed != text.size() || parsed <= 0) {
            return false;
        }
        out = parsed;
        return true;
    } catch (...) {
        return false;
    }
}

bool require_next_arg(int& index, int argc, char** argv, const char*& value) {
    if (index + 1 >= argc || argv[index + 1] == nullptr) {
        return false;
    }
    ++index;
    value = argv[index];
    return true;
}

bool set_room_command(RoomCommandArgs& out, RoomCommand command) {
    if (out.command != RoomCommand::Listen) {
        return false;
    }
    out.command = command;
    return true;
}

bool parse_room_command(int argc, char** argv, RoomCommandArgs& out) {
    for (int i = 1; i < argc; ++i) {
        if (argv[i] == nullptr) {
            return false;
        }

        const std::string name = argv[i];
        const char* value = nullptr;
        if (name == "--room") {
            if (!require_next_arg(i, argc, argv, value) || !parse_u64_option(value, out.room_id)) {
                return false;
            }
        } else if (name == "--senddanmaku") {
            if (!set_room_command(out, RoomCommand::SendDanmaku) || !require_next_arg(i, argc, argv, value)) {
                return false;
            }
            out.danmaku_message = arg_to_utf8(value);
            if (out.danmaku_message.empty()) {
                return false;
            }
        } else if (name == "sendlike" || name == "--sendlike") {
            if (!set_room_command(out, RoomCommand::SendLike) || !require_next_arg(i, argc, argv, value) ||
                !parse_positive_int_arg(value, out.like_count)) {
                return false;
            }
        } else {
            return false;
        }
    }
    return out.room_id != 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return 2;
    }

    const std::string command = argv[1] == nullptr ? std::string{} : std::string{argv[1]};
    if (command == "login") {
        return run_login_command(argc, argv);
    }

    RoomCommandArgs room_command;
    if (!parse_room_command(argc, argv, room_command)) {
        print_usage();
        return 2;
    }

    bili_live_client_options options = bili_live_client_default_options();
    options.room_id = room_command.room_id;
    //options.room_id = 30849777;

    std::signal(SIGINT, on_signal);

    bili_live_client* client = bili_live_client_create(&options);
    if (client == nullptr) {
        std::cerr << "failed to create client.\n";
        return 1;
    }
    g_client = client;
    auto callbacks = make_callbacks();
    bili_live_client_set_callbacks(client, &callbacks);

    LoginCredentials credentials;
    bool credentials_from_cookie = false;
    credentials_from_cookie_or_env(argv[0], credentials, credentials_from_cookie);
    const char* credentials_source = credentials_from_cookie ? "cookie.txt" : "env";
    if (room_command.command == RoomCommand::SendDanmaku || room_command.command == RoomCommand::SendLike) {
        if (has_complete_send_credentials(credentials)) {
            const auto c_credentials = to_c_credentials(credentials);
            bili_live_client_set_login_credentials(client, &c_credentials);
        } else {
            std::cerr << '[' << credentials_source << "] missing required credential(s) for sending command: "
                      << missing_env_names(credentials, false, false) << '\n';
        }
    } else if (has_complete_listen_credentials(credentials)) {
        const bool uid_from_env = credentials.uid != 0;
        const auto c_credentials = to_c_credentials(credentials);
        bili_live_client_set_login_credentials(client, &c_credentials);
        if (!uid_from_env) {
            std::cerr << '[' << credentials_source
                      << "] uid is not set; uid will be fetched from SESSDATA.\n";
        }
    } else {
        std::cerr << '[' << credentials_source << "] incomplete login credentials; missing: "
                  << missing_env_names(credentials, true, false)
                  << ". Listening anonymously.\n";
    }

    bili_live_client_init_room(client);
    const auto room = bili_live_client_room_info(client);
    std::cout << "Room " << room.requested_room_id
              << " resolved to " << room.room_id << '\n';

    if (room_command.command == RoomCommand::SendDanmaku) {
        const auto result = bili_live_client_send_danmaku(client, room_command.danmaku_message.c_str(), 16777215, 25);
        std::cout << "send_danmaku: code=" << result.code << " success=" << std::boolalpha << (result.success != 0)
                  << " message=" << to_console(result.message) << '\n';
        bili_live_client_destroy(client);
        g_client = nullptr;
        return result.success != 0 ? 0 : 1;
    }

    if (room_command.command == RoomCommand::SendLike) {
        constexpr int kMaxLikesPerRequest = 50;
        int success_count = 0;
        int remaining = room_command.like_count;
        int batch_index = 0;
        const int batch_count = (room_command.like_count + kMaxLikesPerRequest - 1) / kMaxLikesPerRequest;
        while (remaining > 0) {
            const int batch_size = (std::min)(remaining, kMaxLikesPerRequest);
            const auto result = bili_live_client_send_like(client, batch_size);
            ++batch_index;
            std::cout << "send_like batch " << batch_index << "/" << batch_count
                      << " likes=" << batch_size
                      << ": code=" << result.code
                      << " success=" << std::boolalpha << (result.success != 0)
                      << " message=" << to_console(result.message) << '\n';
            if (result.success == 0) {
                bili_live_client_destroy(client);
                g_client = nullptr;
                return 1;
            }
            success_count += batch_size;
            remaining -= batch_size;
            if (remaining > 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(400));
            }
        }
        bili_live_client_destroy(client);
        g_client = nullptr;
        return success_count == room_command.like_count ? 0 : 1;
    }

    bili_live_client_start(client);
    while (g_running.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    bili_live_client_stop(client);
    bili_live_client_destroy(client);
    g_client = nullptr;
    return 0;
}
