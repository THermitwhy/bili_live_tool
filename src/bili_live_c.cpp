#include "bili_live_c.h"

#include "bili_live.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <memory>
#include <string_view>
#include <thread>

struct bili_live_client {
    explicit bili_live_client(bili_live::ClientOptions options) : impl(std::move(options)) {}

    bili_live::LiveClient impl;
    bili_live_callbacks callbacks{};
};

namespace {

std::string copy_string(const char* value) {
    return value == nullptr ? std::string{} : std::string{value};
}

void copy_message(char (&out)[256], const std::string& message) {
    const auto count = (std::min)(message.size(), sizeof(out) - 1);
    std::memcpy(out, message.data(), count);
    out[count] = '\0';
}

bili_live::ClientOptions to_cpp_options(const bili_live_client_options* options) {
    bili_live::ClientOptions out;
    if (options == nullptr) {
        return out;
    }

    out.room_id = options->room_id;
    out.uid = options->uid;
    out.sessdata = copy_string(options->sessdata);
    out.bili_jct = copy_string(options->bili_jct);
    out.buvid3 = copy_string(options->buvid3);
    if (options->user_agent != nullptr && *options->user_agent != '\0') {
        out.user_agent = options->user_agent;
    }
    if (options->heartbeat_interval_seconds > 0) {
        out.heartbeat_interval = std::chrono::seconds(options->heartbeat_interval_seconds);
    }
    out.auto_reconnect = options->auto_reconnect != 0;
    return out;
}

bili_live::LoginCredentials to_cpp_credentials(const bili_live_login_credentials* credentials) {
    bili_live::LoginCredentials out;
    if (credentials == nullptr) {
        return out;
    }
    out.sessdata = copy_string(credentials->sessdata);
    out.bili_jct = copy_string(credentials->bili_jct);
    out.buvid3 = copy_string(credentials->buvid3);
    out.uid = credentials->uid;
    return out;
}

bili_live::HandlerCallbacks to_cpp_callbacks(const bili_live_callbacks& callbacks) {
    bili_live::HandlerCallbacks out;
    out.on_heartbeat = [callbacks](const bili_live::HeartbeatEvent& event) {
        if (callbacks.on_heartbeat != nullptr) {
            callbacks.on_heartbeat(event.online, callbacks.user_data);
        }
    };
    out.on_danmaku = [callbacks](const bili_live::DanmakuEvent& event) {
        if (callbacks.on_danmaku != nullptr) {
            callbacks.on_danmaku(event.uid,
                                 event.username.c_str(),
                                 event.message.c_str(),
                                 event.medal_level,
                                 event.medal_name.c_str(),
                                 callbacks.user_data);
        }
    };
    out.on_gift = [callbacks](const bili_live::GiftEvent& event) {
        if (callbacks.on_gift != nullptr) {
            callbacks.on_gift(event.uid,
                              event.username.c_str(),
                              event.gift_name.c_str(),
                              event.count,
                              event.price,
                              callbacks.user_data);
        }
    };
    out.on_enter_room = [callbacks](const bili_live::EnterRoomEvent& event) {
        if (callbacks.on_enter_room != nullptr) {
            callbacks.on_enter_room(event.uid, event.username.c_str(), event.type, callbacks.user_data);
        }
    };
    out.on_super_chat = [callbacks](const bili_live::SuperChatEvent& event) {
        if (callbacks.on_super_chat != nullptr) {
            callbacks.on_super_chat(event.uid,
                                    event.username.c_str(),
                                    event.message.c_str(),
                                    event.price,
                                    callbacks.user_data);
        }
    };
    out.on_unknown_command = [callbacks](const bili_live::UnknownCommandEvent& event) {
        if (callbacks.on_unknown_command != nullptr) {
            callbacks.on_unknown_command(event.command.c_str(), callbacks.user_data);
        }
    };
    out.on_status = [callbacks](std::string_view message) {
        if (callbacks.on_status != nullptr) {
            const std::string text(message);
            callbacks.on_status(text.c_str(), callbacks.user_data);
        }
    };
    out.on_error = [callbacks](std::string_view message) {
        if (callbacks.on_error != nullptr) {
            const std::string text(message);
            callbacks.on_error(text.c_str(), callbacks.user_data);
        }
    };
    out.on_stopped = [callbacks] {
        if (callbacks.on_stopped != nullptr) {
            callbacks.on_stopped(callbacks.user_data);
        }
    };
    return out;
}

} // namespace

extern "C" {

bili_live_client_options bili_live_client_default_options(void) {
    bili_live_client_options out{};
    out.heartbeat_interval_seconds = 30;
    out.auto_reconnect = 1;
    return out;
}

bili_live_client* bili_live_client_create(const bili_live_client_options* options) {
    try {
        return new bili_live_client(to_cpp_options(options));
    } catch (...) {
        return nullptr;
    }
}

void bili_live_client_destroy(bili_live_client* client) {
    delete client;
}

void bili_live_client_set_callbacks(bili_live_client* client, const bili_live_callbacks* callbacks) {
    if (client == nullptr) {
        return;
    }
    client->callbacks = callbacks == nullptr ? bili_live_callbacks{} : *callbacks;
    client->impl.set_handler(std::make_shared<bili_live::Handler>(to_cpp_callbacks(client->callbacks)));
}

int bili_live_client_init_room(bili_live_client* client) {
    if (client == nullptr) {
        return 0;
    }
    return client->impl.init_room() ? 1 : 0;
}

void bili_live_client_start(bili_live_client* client) {
    if (client != nullptr) {
        client->impl.start();
    }
}

void bili_live_client_stop(bili_live_client* client) {
    if (client != nullptr) {
        client->impl.stop();
    }
}

void bili_live_client_run(bili_live_client* client) {
    if (client == nullptr) {
        return;
    }
    client->impl.start();
    while (client->impl.running()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

int bili_live_client_running(const bili_live_client* client) {
    if (client == nullptr) {
        return 0;
    }
    return client->impl.running() ? 1 : 0;
}

bili_live_room_info bili_live_client_room_info(const bili_live_client* client) {
    bili_live_room_info out{};
    if (client == nullptr) {
        return out;
    }
    const auto& room = client->impl.room_info();
    out.requested_room_id = room.requested_room_id;
    out.room_id = room.room_id;
    out.owner_uid = room.owner_uid;
    out.host_count = static_cast<uint32_t>(room.hosts.size());
    return out;
}

bili_live_login_result bili_live_client_login(bili_live_client* client,
                                              const bili_live_login_credentials* credentials) {
    bili_live_login_result out{};
    if (client == nullptr) {
        copy_message(out.message, "client is null");
        return out;
    }

    const auto result = client->impl.login(to_cpp_credentials(credentials));
    out.success = result.success ? 1 : 0;
    out.is_logged_in = result.is_logged_in ? 1 : 0;
    out.uid = result.uid;
    out.code = result.code;
    copy_message(out.message, result.message);
    return out;
}

void bili_live_client_set_login_credentials(bili_live_client* client,
                                            const bili_live_login_credentials* credentials) {
    if (client != nullptr) {
        client->impl.set_login_credentials(to_cpp_credentials(credentials));
    }
}

bili_live_send_danmaku_result bili_live_client_send_danmaku(bili_live_client* client,
                                                            const char* message,
                                                            int color,
                                                            int fontsize) {
    bili_live_send_danmaku_result out{};
    if (client == nullptr) {
        copy_message(out.message, "client is null");
        return out;
    }

    const auto result = client->impl.send_danmaku(copy_string(message), color, fontsize);
    out.success = result.success ? 1 : 0;
    out.code = result.code;
    copy_message(out.message, result.message);
    return out;
}

bili_live_send_like_result bili_live_client_send_like(bili_live_client* client, int click_time) {
    bili_live_send_like_result out{};
    if (client == nullptr) {
        copy_message(out.message, "client is null");
        return out;
    }

    const auto result = client->impl.send_like(click_time);
    out.success = result.success ? 1 : 0;
    out.code = result.code;
    copy_message(out.message, result.message);
    return out;
}

} // extern "C"
