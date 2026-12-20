// Host regression tests for the same inbox and drain policy used by qg_audio.
#include "../main/voice/voice_turn.hpp"
#include <cassert>
#include <cstdio>
#include <string>

using namespace qg_voice;

int main()
{
    qg_audio_state_t state{};
    Inbox box;
    box.reset(true, false);
    assert(!box.allow_audio);
    box.notice(STT, "几点了？");
    box.notice(TTS);
    box.notice(TTS, "现在");
    box.notice(TTS, "九点。");
    assert(box.consume(state) == (STT | TTS));
    assert(state.turn == 1 && !strcmp(state.question, "几点了？") && !strcmp(state.text, "现在九点。"));
    box.notice(TTS, "早上好。");
    box.notice(END);
    assert(box.consume(state) == (TTS | END));
    assert(state.turn == 1 && !strcmp(state.text, "现在九点。早上好。"));

    // Do not re-open RX while the reply is still buffered in UDP/I2S.
    Playback p;
    p.wrote(100);
    p.observe(END, 130);
    assert(!p.drained(369) && p.drained(370));
    p.wrote(340);
    assert(!p.drained(449) && p.drained(450) && p.replied);
    p.observe(LOST, 455);
    assert(p.lost);
    p = {};
    assert(!p.replied && !p.lost && !p.drained(999));

    for (int i = 2; i <= 101; ++i) {
        box.reset(true, false);
        assert(!box.allow_audio);
        box.notice(END); // stale stop, before the new question
        assert(!box.consume(state) && state.text[0]);
        box.notice(STT, "新的问题");
        assert(box.consume(state) == STT && state.turn == unsigned(i) && !state.text[0]);
        assert(box.allow_audio);
        box.notice(TTS, "新的回复");
        assert(box.consume(state) == TTS && !strcmp(state.text, "新的回复"));
        box.notice(END);
        assert(box.consume(state) == END);
    }

    box.used = 46;
    box.notice(TTS, "旧回复");
    box.reset(false, false); // pause
    box.notice(STT, "暂停时到达的旧内容");
    assert(!box.used && !box.allow_audio && box.consume(state) == 0);
    box.reset(true, true); // interrupt or resume
    box.notice(TTS);
    box.notice(TTS, "旧回复");
    box.notice(END);
    assert(!box.allow_audio && !box.consume(state));
    box.notice(STT, "换个话题");
    box.notice(TTS, "好的。");
    assert(box.allow_audio && box.consume(state) == (STT | TTS));
    assert(!strcmp(state.question, "换个话题") && !strcmp(state.text, "好的。"));
    box.notice(LOST);
    box.notice(FAILED);
    box.reset(true, false);
    assert(box.consume(state) == (LOST | FAILED));

    char suffix[9] = {};
    append(suffix, "早安");
    append(suffix, "上海");
    assert(!strcmp(suffix, "上海"));
    append(suffix, "今天会下雨");
    assert(!strcmp(suffix, "下雨"));
    append(suffix, "!");
    assert(!strcmp(suffix, "下雨!"));
    std::string long_text(1500, 'x');
    append(suffix, long_text.c_str());
    assert(!strcmp(suffix, "xxxxxxxx"));
    puts("PASS: continuous turns, mixed STT/TTS, pause, interruption, stale packets, playback drain, UTF-8 captions");
}
