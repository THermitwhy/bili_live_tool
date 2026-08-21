#pragma once

#include <stdint.h>

#if defined(_WIN32)
#if defined(BILI_LIVE_CPP_BUILDING_DLL)
#define BILI_LIVE_API __declspec(dllexport)
#else
#define BILI_LIVE_API __declspec(dllimport)
#endif
#else
#define BILI_LIVE_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct bili_live_client bili_live_client;

typedef struct bili_live_client_options {
    uint64_t room_id;
    uint64_t uid;
    const char* sessdata;
    const char* bili_jct;
    const char* buvid3;
    const char* user_agent;
    int heartbeat_interval_seconds;
    int auto_reconnect;
} bili_live_client_options;

typedef struct bili_live_login_credentials {
    const char* sessdata;
    const char* bili_jct;
    const char* buvid3;
    uint64_t uid;
} bili_live_login_credentials;

typedef struct bili_live_login_result {
    int success;
    int is_logged_in;
    uint64_t uid;
    int code;
    char message[256];
} bili_live_login_result;

typedef struct bili_live_send_danmaku_result {
    int success;
    int code;
    char message[256];
} bili_live_send_danmaku_result;

typedef struct bili_live_send_like_result {
    int success;
    int code;
    char message[256];
} bili_live_send_like_result;

typedef struct bili_live_room_info {
    uint64_t requested_room_id;
    uint64_t room_id;
    uint64_t owner_uid;
    uint32_t host_count;
} bili_live_room_info;

typedef struct bili_live_callbacks {
    void* user_data;
    void (*on_heartbeat)(uint32_t online, void* user_data);
    void (*on_danmaku)(uint64_t uid,
                       const char* username,
                       const char* message,
                       int medal_level,
                       const char* medal_name,
                       void* user_data);
    void (*on_gift)(uint64_t uid,
                    const char* username,
                    const char* gift_name,
                    int count,
                    int price,
                    void* user_data);
    void (*on_enter_room)(uint64_t uid, const char* username, int type, void* user_data);
    void (*on_super_chat)(uint64_t uid,
                          const char* username,
                          const char* message,
                          int price,
                          void* user_data);
    void (*on_unknown_command)(const char* command, void* user_data);
    void (*on_status)(const char* message, void* user_data);
    void (*on_error)(const char* message, void* user_data);
    void (*on_stopped)(void* user_data);
} bili_live_callbacks;

BILI_LIVE_API bili_live_client_options bili_live_client_default_options(void);
BILI_LIVE_API bili_live_client* bili_live_client_create(const bili_live_client_options* options);
BILI_LIVE_API void bili_live_client_destroy(bili_live_client* client);
BILI_LIVE_API void bili_live_client_set_callbacks(bili_live_client* client, const bili_live_callbacks* callbacks);
BILI_LIVE_API int bili_live_client_init_room(bili_live_client* client);
BILI_LIVE_API void bili_live_client_start(bili_live_client* client);
BILI_LIVE_API void bili_live_client_stop(bili_live_client* client);
BILI_LIVE_API void bili_live_client_run(bili_live_client* client);
BILI_LIVE_API int bili_live_client_running(const bili_live_client* client);
BILI_LIVE_API bili_live_room_info bili_live_client_room_info(const bili_live_client* client);
BILI_LIVE_API bili_live_login_result bili_live_client_login(bili_live_client* client,
                                                            const bili_live_login_credentials* credentials);
BILI_LIVE_API void bili_live_client_set_login_credentials(
    bili_live_client* client,
    const bili_live_login_credentials* credentials);
BILI_LIVE_API bili_live_send_danmaku_result bili_live_client_send_danmaku(
    bili_live_client* client,
    const char* message,
    int color,
    int fontsize);
BILI_LIVE_API bili_live_send_like_result bili_live_client_send_like(bili_live_client* client, int click_time);

#ifdef __cplusplus
}
#endif
