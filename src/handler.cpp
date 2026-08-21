#include "bili_live.hpp"

#include <iostream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace bili_live {
namespace {

#ifdef _WIN32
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
#else
std::string to_console(std::string_view utf8) {
    return std::string{utf8};
}
#endif

} // namespace

Handler::Handler() : Handler(std::cout, std::cerr) {}

Handler::Handler(std::ostream& out, std::ostream& err) : out_(&out), err_(&err) {}

Handler::Handler(HandlerCallbacks callbacks)
    : out_(&std::cout), err_(&std::cerr), callbacks_(std::move(callbacks)) {}

void Handler::on_heartbeat(const HeartbeatEvent& event) {
    if (callbacks_.on_heartbeat) {
        callbacks_.on_heartbeat(event);
        return;
    }
    *out_ << "[online] " << event.online << '\n';
}

void Handler::on_danmaku(const DanmakuEvent& event) {
    if (callbacks_.on_danmaku) {
        callbacks_.on_danmaku(event);
        return;
    }
    *out_ << "[danmaku] " << to_console(event.username) << ": " << to_console(event.message) << '\n';
}

void Handler::on_gift(const GiftEvent& event) {
    if (callbacks_.on_gift) {
        callbacks_.on_gift(event);
        return;
    }
    *out_ << "[gift] " << to_console(event.username) << " -> " << to_console(event.gift_name)
          << " x" << event.count << '\n';
}

void Handler::on_enter_room(const EnterRoomEvent& event) {
    if (callbacks_.on_enter_room) {
        callbacks_.on_enter_room(event);
        return;
    }
    *out_ << "[enter] " << to_console(event.username) << " uid=" << event.uid << '\n';
}

void Handler::on_super_chat(const SuperChatEvent& event) {
    if (callbacks_.on_super_chat) {
        callbacks_.on_super_chat(event);
        return;
    }
    *out_ << "[superchat] " << to_console(event.username) << " CNY " << event.price
          << ": " << to_console(event.message) << '\n';
}

void Handler::on_unknown_command(const UnknownCommandEvent& event) {
    if (callbacks_.on_unknown_command) {
        callbacks_.on_unknown_command(event);
        return;
    }
    (void)event;
    //*out_ << "[unknown] " << event.command << '\n';
}

void Handler::on_status(std::string_view message) {
    if (callbacks_.on_status) {
        callbacks_.on_status(message);
        return;
    }
    *out_ << "[status] " << to_console(message) << '\n';
}

void Handler::on_error(std::string_view message) {
    if (callbacks_.on_error) {
        callbacks_.on_error(message);
        return;
    }
    *err_ << "[error] " << to_console(message) << '\n';
}

void Handler::on_stopped() {
    if (callbacks_.on_stopped) {
        callbacks_.on_stopped();
    }
}

} // namespace bili_live
