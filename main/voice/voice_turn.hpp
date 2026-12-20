// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../qg_audio.h"
#include <cstring>
#include <stddef.h>

namespace qg_voice {
enum Notice : unsigned { STT = 1, TTS = 2, END = 4, FAILED = 8, LOST = 16, OVERFLOW = 32 };

// Keep recent complete UTF-8 characters when a response outgrows its bounded
// caption. The server sends each sentence separately, sometimes in one tick.
template<size_t N>
inline void append(char (&dest)[N], const char *src)
{
    if (!src || !*src) return;
    size_t have = std::strlen(dest), incoming = std::strlen(src);
    if (incoming >= N) {
        src += incoming - (N - 1);
        while ((static_cast<unsigned char>(*src) & 0xc0) == 0x80) ++src;
        have = 0;
        incoming = std::strlen(src);
    } else if (have + incoming >= N) {
        size_t skip = have + incoming - (N - 1);
        while ((static_cast<unsigned char>(dest[skip]) & 0xc0) == 0x80) ++skip;
        have -= skip;
        std::memmove(dest, dest + skip, have);
    }
    std::memcpy(dest + have, src, incoming + 1);
}

// The worker consumes this inbox under the same lock that protects the audio
// ring. Control events and UDP audio arrive independently.
struct Inbox {
    unsigned flags = 0, read = 0, used = 0;
    bool wait_for_user = false, accepting = false, fresh = false, allow_audio = false;
    char question[sizeof(qg_audio_state_t::question)] = {};
    char answer[sizeof(qg_audio_state_t::text)] = {};

    void reset(bool listen, bool interrupted)
    {
        flags &= FAILED | LOST;
        read = used = 0;
        accepting = listen;
        wait_for_user = interrupted;
        allow_audio = false;
        fresh = true;
        question[0] = answer[0] = 0;
    }

    void notice(unsigned event, const char *text = nullptr)
    {
        if (event & (FAILED | LOST)) {
            flags |= event;
            return;
        }
        if (!accepting) return;
        if (event == STT) {
            if (!text || !*text) return;
            wait_for_user = false;
            question[0] = 0;
            append(question, text);
        } else if (wait_for_user || (event == END && !allow_audio)) {
            // An abort has no turn ID. Its old sentences/stop cannot start
            // another playback before the server recognizes the new question.
            return;
        } else if (event == TTS) {
            append(answer, text);
        }
        if (event == STT || event == TTS) allow_audio = true;
        flags |= event;
    }

    unsigned consume(qg_audio_state_t &state)
    {
        const unsigned result = flags;
        flags = 0;
        if (fresh && (result & (STT | TTS))) {
            fresh = false;
            ++state.turn;
            state.question[0] = state.text[0] = 0;
        }
        if (question[0]) {
            state.question[0] = 0;
            append(state.question, question);
            question[0] = 0;
        }
        append(state.text, answer);
        answer[0] = 0;
        return result;
    }
};

struct Playback {
    bool replied = false, lost = false;
    uint64_t until = 0;
    void observe(unsigned flags, uint64_t at)
    {
        if (flags & END) until = at + 240; // UDP may follow the stop message.
        if (flags & LOST) lost = true;
    }
    void wrote(uint64_t at)
    {
        replied = true;
        // The six queued I2S descriptors span 60 ms. Allow the speaker to
        // settle before re-enabling the microphone.
        if (until && until < at + 110) until = at + 110;
    }
    bool drained(uint64_t at) const { return until && at >= until; }
};
} // namespace qg_voice
