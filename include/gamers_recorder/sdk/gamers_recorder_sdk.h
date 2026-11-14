#ifndef GAMERS_RECORDER_SDK_H
#define GAMERS_RECORDER_SDK_H

/*
 * gamers_recorder Public Application / Game Timeline SDK (v0.1.0)
 * Allows games and desktop applications to emit timeline markers, game states,
 * and custom metadata to gamers_recorder via Windows Named Pipe IPC.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GAMERS_RECORDER_PIPE_NAME "\\\\.\\pipe\\gamers_recorder_events"

typedef struct GamersRecorderSdkEvent {
    const char* name;           /* e.g. "Boss Defeated", "Pentakill" */
    const char* description;    /* e.g. "Defeated Malenia in 2m14s" */
    const char* icon;           /* e.g. "trophy", "sword", "skull" */
    const char* color;          /* Hex color e.g. "#F59E0B" */
    const char* game_state;     /* e.g. "InGame", "Lobby", "Cutscene" */
    const char* game_mode;      /* e.g. "Ranked", "Campaign", "Co-op" */
    const char* metadata_json;  /* Arbitrary JSON object e.g. "{\"level\":\"4-2\",\"quest\":\"Main\"}" */
    int64_t timestamp_ms;       /* 0 = use current recorder timestamp */
} GamersRecorderSdkEvent;

/* Formats a GamersRecorderSdkEvent into a single-line JSON payload suitable for writing to GAMERS_RECORDER_PIPE_NAME.
 * Returns number of bytes written (excluding null terminator), or -1 if buffer is too small. */
int gamers_recorder_sdk_format_event_json(
    const GamersRecorderSdkEvent* ev,
    char* out_buffer,
    int out_buffer_size
);

/* Sends an event directly over the local Named Pipe to a running gamers_recorder instance.
 * Returns 1 on success, 0 if recorder is not running or pipe is unavailable. */
int gamers_recorder_sdk_send_event(const GamersRecorderSdkEvent* ev);

#ifdef __cplusplus
}
#endif

#endif /* GAMERS_RECORDER_SDK_H */
