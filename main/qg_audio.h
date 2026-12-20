#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    QG_VOICE_IDLE, QG_VOICE_CONNECTING, QG_VOICE_ACTIVATION, QG_VOICE_LISTENING,
    QG_VOICE_THINKING, QG_VOICE_SPEAKING, QG_VOICE_PAUSED, QG_VOICE_ERROR
} qg_voice_state_t;
typedef struct {
    qg_voice_state_t voice;
    char status[96];      // Voice hint, activation code, or error.
    unsigned turn;        // Starts at 1 for the first reply in this conversation.
    char question[320];   // User transcription, retained until the next turn.
    char text[640];       // Assistant reply, or instructions during activation.
    char title[128];      // Current MP3 basename.
    char music_status[96];
    unsigned track, tracks;   // 1-based, or zero if no music.
    unsigned progress;        // 0..1000, estimated from file position
    bool playing, audio_ready;
    uint8_t volume;
} qg_audio_state_t;
typedef enum {
    QG_TALK, QG_STOP, QG_MUSIC_SCAN, QG_MUSIC_PLAY_PAUSE, QG_MUSIC_PREV,
    QG_MUSIC_NEXT, QG_MUSIC_SEEK, QG_MUSIC_STOP, QG_VOLUME, QG_CHIME, QG_PAUSE
} qg_audio_cmd_t;

bool qg_audio_init(void);
void qg_audio_network(bool online);
// QG_TALK starts/resumes, or interrupts a reply. QG_PAUSE silences both I/O paths.
// Nonzero QG_STOP also clears captions. Nonzero QG_MUSIC_STOP frees the music index.
bool qg_audio_command(qg_audio_cmd_t command, int value);
void qg_audio_snapshot(qg_audio_state_t *out);
bool qg_audio_sd_busy(void);
#ifdef __cplusplus
}
#endif
