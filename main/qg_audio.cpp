// SPDX-License-Identifier: Apache-2.0
// Board pinout and audio profile follow Waveshare's ESP32-C5-Touch-LCD-3.5 factory example.
#include "qg_audio.h"
#include "board.h"
#include "voice/XiaozhiActivationClient.hpp"
#include "voice/XiaozhiClient.hpp"
#include "voice/mp3_stream.hpp"
#include "voice/voice_turn.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <dirent.h>
#include <errno.h>
#include <new>
#include <strings.h>
#include <sys/stat.h>

#include "driver/i2s_std.h"
#include "esp_ae_rate_cvt.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mp3_dec.h"
#include "esp_opus_dec.h"
#include "esp_opus_enc.h"
#include "esp_timer.h"
#include "esp_xiaozhi_info.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"

namespace {
using Client = esp_brookesia::apps::XiaozhiClient;
using Activation = esp_brookesia::apps::XiaozhiActivationClient;
constexpr char TAG[] = "qg_audio";
constexpr char folder[] = "/sdcard/music";
constexpr int rate = 24000;
constexpr unsigned max_tracks = 512;
constexpr size_t chunk = 240; // 10 ms, stereo, signed 16-bit.
constexpr unsigned packet_count = 96;

struct Command { qg_audio_cmd_t kind; int value; unsigned music_generation; };
struct Packet { uint16_t size; uint8_t data[1456]; };
struct Buffers {
    int16_t io[chunk * 2];
    int16_t pcm[4096];
    int16_t converted[4096];
    int16_t frame[960]; // 60 ms of 16 kHz mono
    uint8_t compressed[2048];
};
static Buffers *buf;
static QueueHandle_t commands;
static SemaphoreHandle_t lock;
static EXT_RAM_BSS_ATTR qg_audio_state_t state;
static EXT_RAM_BSS_ATTR qg_audio_state_t visible;
static std::atomic<bool> online, sd_busy;
static std::atomic<unsigned> music_generation;
static unsigned music_seen;
enum Intent { NONE, TALK, PAUSE, STOP, CLEAR };
static std::atomic<Intent> intent;
static bool active;
static uint64_t save_after;

static uint64_t now() { return uint64_t(esp_timer_get_time()) / 1000; }

template<size_t N>
void copy_text(char (&dest)[N], const char *src)
{
    size_t n = 0;
    while (n < N && src[n]) ++n;
    if (n == N) {
        --n;
        while (n && (uint8_t(src[n]) & 0xc0) == 0x80) --n;
    }
    memcpy(dest, src, n);
    dest[n] = 0;
}

// Only the worker mutates state. Network callbacks hand off event flags and
// compressed packets. The UI sees a short coherent copy, never a network lock.
static void publish()
{
    xSemaphoreTake(lock, portMAX_DELAY);
    visible = state;
    xSemaphoreGive(lock);
}
static void voice(qg_voice_state_t s, const char *status)
{
    state.voice = s;
    copy_text(state.status, status);
    publish();
}
static void save_volume()
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open_from_partition("qg_prefs", "audio", NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_u8(nvs, "volume", state.volume);
        if (err == ESP_OK) err = nvs_commit(nvs);
        nvs_close(nvs);
    }
    if (err != ESP_OK) ESP_LOGW(TAG, "Volume save: %s", esp_err_to_name(err));
    save_after = 0;
}

static i2s_chan_handle_t tx, rx;
static esp_codec_dev_handle_t codec;
static bool tx_on, rx_on, amp_on;

static bool init_codec()
{
    auto bus = board_i2c();
    if (!bus || board_amp(false) != ESP_OK ||
        i2c_master_probe(bus, ES8311_CODEC_DEFAULT_ADDR >> 1, 100) != ESP_OK) return false;

    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.dma_desc_num = 6;
    chan.dma_frame_num = chunk;
    chan.auto_clear_after_cb = true;
    if (i2s_new_channel(&chan, &tx, &rx) != ESP_OK) return false;
    i2s_std_config_t cfg = {};
    cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(rate);
    cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    cfg.gpio_cfg.mclk = GPIO_NUM_NC;
    cfg.gpio_cfg.bclk = GPIO_NUM_23;
    cfg.gpio_cfg.ws = GPIO_NUM_10;
    cfg.gpio_cfg.dout = GPIO_NUM_25;
    cfg.gpio_cfg.din = GPIO_NUM_24;
    if (i2s_channel_init_std_mode(tx, &cfg) != ESP_OK ||
        i2s_channel_init_std_mode(rx, &cfg) != ESP_OK) return false;

    audio_codec_i2s_cfg_t data = {};
    data.port = I2S_NUM_0;
    data.tx_handle = tx;
    data.rx_handle = rx;
    audio_codec_i2c_cfg_t ctrl = {};
    ctrl.port = I2C_NUM_0;
    ctrl.addr = ES8311_CODEC_DEFAULT_ADDR;
    ctrl.bus_handle = bus;
    es8311_codec_cfg_t chip = {};
    chip.codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH;
    chip.ctrl_if = audio_codec_new_i2c_ctrl(&ctrl);
    chip.gpio_if = audio_codec_new_gpio();
    chip.pa_pin = GPIO_NUM_NC;
    chip.use_mclk = false;
    chip.hw_gain.pa_voltage = 5.0f;
    chip.hw_gain.codec_dac_voltage = 3.3f;
    if (!chip.ctrl_if || !chip.gpio_if) return false;
    esp_codec_dev_cfg_t dev = {};
    dev.dev_type = ESP_CODEC_DEV_TYPE_IN_OUT;
    dev.data_if = audio_codec_new_i2s_data(&data);
    dev.codec_if = es8311_codec_new(&chip);
    if (!dev.data_if || !dev.codec_if || !(codec = esp_codec_dev_new(&dev))) return false;

    // The codec driver disables both channels before setting the sample format,
    // then enables them again. Supply running channels as the factory BSP does.
    if (i2s_channel_enable(tx) != ESP_OK) return false;
    if (i2s_channel_enable(rx) != ESP_OK) {
        i2s_channel_disable(tx);
        return false;
    }
    esp_codec_dev_sample_info_t format = {};
    format.sample_rate = rate;
    format.channel = 2;
    format.bits_per_sample = 16;
    const int opened = esp_codec_dev_open(codec, &format);
    // Leave no input DMA running, including on a failed codec setup.
    const auto input = i2s_channel_disable(rx);
    const auto output = i2s_channel_disable(tx);
    if (opened != ESP_CODEC_DEV_OK || input != ESP_OK || output != ESP_OK) return false;
    return esp_codec_dev_set_out_vol(codec, state.volume) == ESP_CODEC_DEV_OK &&
           esp_codec_dev_set_in_gain(codec, 40.0f) == ESP_CODEC_DEV_OK;
}

static void stop_input()
{
    if (rx_on) {
        i2s_channel_disable(rx);
        rx_on = false;
        memset(buf->frame, 0, sizeof(buf->frame));
    }
}

static void silence()
{
    stop_input();
    if (amp_on) {
        board_amp(false);
        amp_on = false;
    }
    if (tx_on) {
        i2s_channel_disable(tx);
        tx_on = false;
    }
}

static bool clock_on()
{
    if (!tx_on) {
        // Disabling TX resets its queue but can leave unplayed audio in DMA.
        // Clear all six descriptors before enabling the amplifier again.
        memset(buf->io, 0, sizeof(buf->io));
        for (unsigned i = 0; i < 6; ++i) {
            size_t loaded = 0;
            if (i2s_channel_preload_data(tx, buf->io, sizeof(buf->io), &loaded) != ESP_OK ||
                loaded != sizeof(buf->io)) return false;
        }
        tx_on = i2s_channel_enable(tx) == ESP_OK;
    }
    return tx_on;
}

static bool write_pcm(const int16_t *samples, size_t count)
{
    if (!clock_on()) return false;
    if (!amp_on && state.volume) {
        if (board_amp(true) != ESP_OK) return false;
        amp_on = true;
    }
    while (count) {
        if (active ? (!online || intent != NONE) : (music_seen != music_generation)) return true;
        size_t n = std::min(chunk, count), written = 0;
        for (size_t i = 0; i < n; ++i) buf->io[2*i] = buf->io[2*i+1] = samples[i];
        if (i2s_channel_write(tx, buf->io, n * 4, &written, 100) != ESP_OK ||
            written != n * 4) return false;
        count -= n;
        samples += n;
    }
    return true;
}

static void chime()
{
    if (!state.audio_ready || active || state.playing || !state.volume) return;
    for (int i = 0; i < 3360; ++i) {
        float envelope = std::min(1.f, i / 180.f) * (1.f - i / 3360.f);
        buf->pcm[i] = int16_t(5500.f * envelope * sinf(i * 6.2831853f * 880 / rate));
    }
    if (write_pcm(buf->pcm, 3360)) vTaskDelay(pdMS_TO_TICKS(65));
    silence();
}

static esp_ae_rate_cvt_handle_t converter;
static unsigned source_hz;
static void close_rate()
{
    if (converter) esp_ae_rate_cvt_close(converter);
    converter = nullptr;
    source_hz = 0;
}
static bool convert(unsigned src, unsigned dst, int16_t *input, unsigned samples, uint32_t &nout)
{
    if (src != source_hz) {
        close_rate();
        esp_ae_rate_cvt_cfg_t cfg = {};
        cfg.src_rate = src;
        cfg.dest_rate = dst;
        cfg.channel = 1;
        cfg.bits_per_sample = 16;
        cfg.complexity = 2;
        cfg.perf_type = ESP_AE_RATE_CVT_PERF_TYPE_SPEED;
        if (esp_ae_rate_cvt_open(&cfg, &converter) != ESP_AE_ERR_OK) return false;
        source_hz = src;
    }
    nout = sizeof(buf->converted) / sizeof(int16_t);
    return esp_ae_rate_cvt_process(converter, input, samples, buf->converted, &nout) == ESP_AE_ERR_OK;
}

// Local playback. Keep names and the streaming buffer in PSRAM. A paused player
// owns neither a file descriptor nor the audio device, so the card can unmount.
using Path = char[320];
static Path *tracks;
static FILE *song;
static void *mp3_decoder;
static long song_start, song_end, resume_byte;
static unsigned bad_frames;
static bool decoded;

static void close_song(const char *message)
{
    if (song) {
        const long offset = ftell(song);
        if (offset >= 0) resume_byte = offset;
        fclose(song);
        song = nullptr;
    }
    if (mp3_decoder) esp_mp3_dec_close(mp3_decoder);
    mp3_decoder = nullptr;
    if (!active) {
        silence();
        close_rate();
    }
    sd_busy = false;
    state.playing = false;
    copy_text(state.music_status, message);
}

static void select_track(unsigned number)
{
    state.track = number;
    state.progress = 0;
    resume_byte = 0;
    state.title[0] = 0;
    if (!number) return;
    const char *name = strrchr(tracks[number-1], '/') + 1;
    copy_text(state.title, name);
    char *ext = strrchr(state.title, '.');
    if (ext && !strcasecmp(ext, ".mp3")) *ext = 0;
}

static void scan()
{
    if (state.playing || active) return;
    sd_busy = true;
    Path previous = {};
    if (state.track) strcpy(previous, tracks[state.track-1]);
    state.tracks = 0;
    if (!tracks) tracks = static_cast<Path *>(heap_caps_malloc(max_tracks * sizeof(Path), MALLOC_CAP_SPIRAM));
    DIR *dir = tracks && board_sd_ready() ? opendir(folder) : nullptr;
    const char *message = !tracks ? "音乐列表内存不足" : board_sd_ready() ? "请将 MP3 放入 /music" : "未检测到存储卡";
    if (dir) {
        while (state.tracks < max_tracks && board_sd_ready() && intent == NONE &&
               music_seen == music_generation) {
            errno = 0;
            auto entry = readdir(dir);
            if (!entry) {
                if (errno) message = "存储卡读取失败";
                break;
            }
            auto name = entry->d_name;
            auto ext = strrchr(name, '.');
            if (name[0] == '.' || !ext || strcasecmp(ext, ".mp3") || entry->d_type == DT_DIR) continue;
            const int len = snprintf(tracks[state.tracks], sizeof(Path), "%s/%s", folder, name);
            if (len > 0 && len < int(sizeof(Path))) ++state.tracks;
        }
        closedir(dir);
    }
    sd_busy = false;
    if (!state.tracks) {
        select_track(0);
    } else {
        qsort(tracks, state.tracks, sizeof(Path), [](const void *a, const void *b) {
            return strcasecmp(static_cast<const char *>(a), static_cast<const char *>(b));
        });
        unsigned i = 0;
        while (i < state.tracks && strcmp(previous, tracks[i])) ++i;
        if (i == state.tracks) select_track(1);
        else state.track = i + 1;
        message = state.tracks == max_tracks ? "显示前 512 首" : "本地音乐";
    }
    copy_text(state.music_status, message);
}

static void open_song()
{
    if (active || music_seen != music_generation) return;
    if (!state.tracks) scan();
    if (!state.track || music_seen != music_generation) return;
    if (!state.audio_ready) return close_song("音频设备不可用");
    sd_busy = true;
    if (!board_sd_ready()) return close_song("未检测到存储卡");
    song = fopen(tracks[state.track-1], "rb");
    if (!song) return close_song("无法读取歌曲，请重新扫描");
    setvbuf(song, nullptr, _IOFBF, 8192);
    song_start = mp3::first_byte(song);
    if (song_start < 0 || fseek(song, 0, SEEK_END) || (song_end = ftell(song)) <= song_start)
        return close_song("无法读取 MP3");
    if (state.progress == 1000) {
        state.progress = 0;
        resume_byte = 0;
    }
    long start = song_start + (int64_t(song_end - song_start) * state.progress) / 1000;
    if (resume_byte >= song_start && resume_byte < song_end) start = resume_byte;
    if (!mp3::seek(song, song_start, start, buf->compressed, sizeof(buf->compressed)) ||
        esp_mp3_dec_open(nullptr, 0, &mp3_decoder) != ESP_AUDIO_ERR_OK)
        return close_song("无法开始播放");
    bad_frames = 0;
    decoded = false;
    copy_text(state.music_status, "正在读取");
}

static void music_step()
{
    if (!board_sd_ready()) return close_song("存储卡已移除");
    int size = mp3::read_frame(song, buf->compressed, sizeof(buf->compressed));
    if (!size && decoded) {
        vTaskDelay(pdMS_TO_TICKS(65));
        close_song("播放结束");
        state.progress = 1000;
        resume_byte = 0;
        if (state.track < state.tracks) {
            select_track(state.track + 1);
            open_song();
        }
        return;
    }
    if (size <= 0) return close_song("文件损坏或存储卡读取失败");
    esp_audio_dec_in_raw_t raw = {};
    raw.buffer = buf->compressed;
    raw.len = size;
    esp_audio_dec_out_frame_t frame = {};
    frame.buffer = reinterpret_cast<uint8_t *>(buf->pcm);
    frame.len = sizeof(buf->pcm);
    esp_audio_dec_info_t info = {};
    if (esp_mp3_dec_decode(mp3_decoder, &raw, &frame, &info) != ESP_AUDIO_ERR_OK ||
        raw.consumed != raw.len || !frame.decoded_size) {
        // A seek may land after a Layer III bit reservoir boundary.
        if (++bad_frames > 12) close_song("MP3 解码失败");
        return;
    }
    if (info.bits_per_sample != 16 || !info.sample_rate || (info.channel != 1 && info.channel != 2))
        return close_song("不支持的音频格式");
    bad_frames = 0;
    uint32_t samples = frame.decoded_size / 2 / info.channel;
    if (info.channel == 2) {
        for (unsigned i = 0; i < samples; ++i)
            buf->pcm[i] = (int(buf->pcm[i*2]) + buf->pcm[i*2+1]) / 2;
    }
    const int16_t *pcm = buf->pcm;
    if (info.sample_rate != rate) {
        if (!convert(info.sample_rate, rate, buf->pcm, samples, samples))
            return close_song("采样率转换失败");
        pcm = buf->converted;
    }
    if (!samples) return;
    if (!write_pcm(pcm, samples)) return close_song("音频输出失败");
    decoded = state.playing = true;
    const long pos = ftell(song);
    if (pos < song_start || pos > song_end) return close_song("存储卡读取失败");
    state.progress = unsigned((int64_t(pos - song_start) * 1000) / (song_end - song_start));
    copy_text(state.music_status, "正在播放");
}

// The transport owns its callbacks. Keep this mailbox valid until stop() has
// drained the component and unregistered its event handlers.
using namespace qg_voice;
static struct Mailbox : Inbox {
    Packet *packets;
} mailbox;
static Client *client;
static void *encoder, *decoder;
static int encoded_capacity;
static unsigned frame_samples;
static uint64_t deadline, poll_after;
static Playback playback;

static void notice(unsigned flags, const char *text = nullptr)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    mailbox.notice(flags, text);
    xSemaphoreGive(lock);
}

static Client::Callbacks callbacks()
{
    Client::Callbacks cb;
    cb.onDisconnected = cb.onServerGoodbye = cb.onAudioChannelClosed = [] { notice(LOST); };
    cb.onError = [](esp_err_t, const std::string &) { notice(FAILED); };
    cb.onText = [](Client::TextRole role, const std::string &text) {
        notice(role == Client::TextRole::User ? STT : TTS, text.c_str());
    };
    cb.onTts = [](Client::TtsState s, const std::string &) {
        if (s == Client::TtsState::Stop) notice(END);
        // esp_xiaozhi emits SentenceStart and CHAT_TEXT for the same sentence.
        // Only the latter supplies captions, to avoid duplicating each phrase.
        else if (s == Client::TtsState::Start) notice(TTS);
    };
    cb.onAudio = [](const uint8_t *data, size_t length, int, int, uint32_t) {
        if (!data || !length) return;
        xSemaphoreTake(lock, portMAX_DELAY);
        if (!mailbox.allow_audio || !mailbox.packets) {
            xSemaphoreGive(lock);
            return;
        }
        if (length > sizeof(Packet::data) || mailbox.used == packet_count) {
            mailbox.flags |= OVERFLOW;
        } else {
            auto &p = mailbox.packets[(mailbox.read + mailbox.used) % packet_count];
            p.size = length;
            memcpy(p.data, data, length);
            ++mailbox.used;
            mailbox.flags |= TTS;
        }
        xSemaphoreGive(lock);
    };
    return cb;
}

static void finish(const char *message = nullptr, bool cancel = false, bool paused = false)
{
    silence();
    active = false;
    if (state.voice == QG_VOICE_ACTIVATION) {
        memset(state.text, 0, sizeof(state.text));
        memset(state.status, 0, sizeof(state.status));
    }
    const auto old = state.voice;
    if (paused) voice(QG_VOICE_PAUSED, message ? message : "点按继续，即可接着聊");
    else voice(message ? QG_VOICE_ERROR : QG_VOICE_IDLE, message ? message : "开始对话");
    if (client) {
        if (client->isAudioChannelOpen()) {
            if (cancel && old == QG_VOICE_LISTENING) client->sendStopListening();
            if (cancel && (old == QG_VOICE_SPEAKING || old == QG_VOICE_THINKING))
                client->sendAbortSpeaking(Client::AbortReason::None);
            client->closeAudioChannel();
        }
        delete client;
        client = nullptr;
    }
    if (encoder) esp_opus_enc_close(encoder);
    if (decoder) esp_opus_dec_close(decoder);
    encoder = decoder = nullptr;
    close_rate();
    free(mailbox.packets);
    mailbox = {};
    if (buf) memset(buf, 0, sizeof(*buf));
}

static bool speech_codecs()
{
    esp_opus_enc_config_t enc = ESP_OPUS_ENC_CONFIG_DEFAULT();
    enc.sample_rate = 16000;
    enc.channel = 1;
    enc.bits_per_sample = 16;
    enc.bitrate = ESP_OPUS_BITRATE_AUTO;
    enc.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_60_MS;
    enc.application_mode = ESP_OPUS_ENC_APPLICATION_AUDIO;
    enc.complexity = 0;
    enc.enable_dtx = true;
    enc.enable_vbr = true;
    int input = 0;
    if (esp_opus_enc_open(&enc, sizeof(enc), &encoder) != ESP_AUDIO_ERR_OK ||
        esp_opus_enc_get_frame_size(encoder, &input, &encoded_capacity) != ESP_AUDIO_ERR_OK ||
        input != int(sizeof(buf->frame)) || encoded_capacity <= 0 ||
        encoded_capacity > int(sizeof(buf->compressed))) return false;
    esp_opus_dec_cfg_t dec = ESP_OPUS_DEC_CONFIG_DEFAULT();
    dec.sample_rate = rate;
    dec.channel = 1;
    dec.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_60_MS;
    return esp_opus_dec_open(&dec, sizeof(dec), &decoder) == ESP_AUDIO_ERR_OK;
}

#ifdef QG_DIAGNOSTICS
// Exercise the linked C5 codec binaries in RAM, with the I2S channels stopped.
// Neither the network, microphone, amplifier nor TF card participates.
static void diagnostic()
{
    bool opus = speech_codecs();
    unsigned samples = 0;
    for (unsigned i = 0; opus && i < 8 && samples < 960; ++i) {
        for (unsigned j = 0; j < chunk; ++j)
            buf->pcm[j] = int16_t(6000.f * sinf(j * 6.2831853f * 500 / rate));
        uint32_t converted = 0;
        opus = convert(rate, 16000, buf->pcm, chunk, converted);
        converted = std::min<uint32_t>(converted, 960 - samples);
        if (opus) {
            memcpy(buf->frame + samples, buf->converted, converted * sizeof(int16_t));
            samples += converted;
        }
    }
    esp_audio_enc_in_frame_t in = {};
    in.buffer = reinterpret_cast<uint8_t *>(buf->frame);
    in.len = sizeof(buf->frame);
    esp_audio_enc_out_frame_t encoded = {};
    encoded.buffer = buf->compressed;
    encoded.len = encoded_capacity;
    opus = opus && samples == 960 &&
           esp_opus_enc_process(encoder, &in, &encoded) == ESP_AUDIO_ERR_OK && encoded.encoded_bytes;
    esp_audio_dec_in_raw_t raw = {};
    raw.buffer = buf->compressed;
    raw.len = encoded.encoded_bytes;
    esp_audio_dec_out_frame_t frame = {};
    frame.buffer = reinterpret_cast<uint8_t *>(buf->pcm);
    frame.len = sizeof(buf->pcm);
    esp_audio_dec_info_t info = {};
    memset(buf->pcm, 0, sizeof(buf->pcm));
    opus = opus && esp_opus_dec_decode(decoder, &raw, &frame, &info) == ESP_AUDIO_ERR_OK &&
           frame.decoded_size == 1440 * sizeof(int16_t) &&
           std::any_of(buf->pcm, buf->pcm + 1440, [](int16_t v) { return v != 0; });
    ESP_LOGI(TAG, "RAM test resample + Opus %s, input=%u capacity=%d coded=%u PCM=%u",
             opus ? "PASS" : "FAIL", samples, encoded_capacity, unsigned(encoded.encoded_bytes),
             unsigned(frame.decoded_size));
    if (encoder) esp_opus_enc_close(encoder);
    if (decoder) esp_opus_dec_close(decoder);
    encoder = decoder = nullptr;
    close_rate();

    // One synthetic MPEG-1 Layer III stereo frame. Zero side information and
    // zero main data describe silence at 128 kbit/s and 44.1 kHz.
    memset(buf->compressed, 0, sizeof(buf->compressed));
    buf->compressed[0] = 0xff;
    buf->compressed[1] = 0xfb;
    buf->compressed[2] = 0x90;
    raw = {};
    raw.buffer = buf->compressed;
    raw.len = mp3::frame_bytes(raw.buffer);
    frame.decoded_size = 0;
    info = {};
    void *mp3 = nullptr;
    const bool music = esp_mp3_dec_open(nullptr, 0, &mp3) == ESP_AUDIO_ERR_OK &&
        esp_mp3_dec_decode(mp3, &raw, &frame, &info) == ESP_AUDIO_ERR_OK &&
        raw.consumed == 417 && frame.decoded_size == 4608 && info.sample_rate == 44100 &&
        info.channel == 2 && info.bits_per_sample == 16;
    if (mp3) esp_mp3_dec_close(mp3);
    ESP_LOGI(TAG, "RAM test MP3 %s, compressed=%u PCM=%u stack_min=%u",
             music ? "PASS" : "FAIL", unsigned(raw.consumed), unsigned(frame.decoded_size),
             unsigned(uxTaskGetStackHighWaterMark(nullptr)));
    memset(buf, 0, sizeof(*buf));
}
#endif

static bool cancelled() { return !online || intent != NONE; }

static void start_voice()
{
    if (active) finish(nullptr, true);
    if (!online) return voice(QG_VOICE_ERROR, "请先连接无线网络");
    if (!state.audio_ready) return voice(QG_VOICE_ERROR, "音频设备不可用");
    if (song) close_song("已暂停");
    active = true;
    frame_samples = 0;
    playback = {};
    deadline = now() + 180000;
    poll_after = 0;
    if (state.voice != QG_VOICE_PAUSED) {
        state.turn = 0;
        state.question[0] = state.text[0] = 0;
    }
    voice(QG_VOICE_CONNECTING, "正在连接小智");
}

static void prepare()
{
    if (now() < poll_after) return;
    struct Service {
        esp_xiaozhi_chat_info_t info = {};
        ~Service() { esp_xiaozhi_chat_free_info(&info); }
    } service;
    auto &info = service.info;
    const bool binding = state.voice == QG_VOICE_ACTIVATION;
    esp_err_t result = esp_xiaozhi_chat_get_info(&info);
    if (cancelled()) return;
    if (result != ESP_OK) {
        ESP_LOGW(TAG, "Official service info: %s", esp_err_to_name(result));
        return finish("连接失败，请检查网络和时间");
    }
    if (info.has_activation_code || info.has_activation_challenge) {
        char hint[96];
        if (info.has_activation_code && info.activation_code && info.activation_code[0]) {
            snprintf(hint, sizeof(hint), "激活码 %.24s", info.activation_code);
        } else {
            copy_text(hint, "等待小智激活");
        }
        copy_text(state.text, "在手机打开 xiaozhi.me，登录后添加设备并输入激活码");
        voice(QG_VOICE_ACTIVATION, hint);
        int delay = 3000;
        if (info.has_activation_challenge && info.activation_challenge && info.activation_challenge[0]) {
            Activation api;
            Activation::Info request;
            request.state = Activation::BindingState::ActivationRequired;
            request.challenge = info.activation_challenge;
            int http = 0;
            result = api.activate(request, http);
            if (result == ESP_OK) delay = 500;
            else if (result != ESP_ERR_TIMEOUT && !info.has_activation_code)
                return finish("激活失败，请重试");
        }
        poll_after = now() + delay;
        return;
    }
    if (!info.has_mqtt_config && !info.has_websocket_config)
        return finish("小智未返回连接信息");
    if (binding) {
        // Activation can take minutes. Require a fresh tap before enabling RX.
        finish();
        return voice(QG_VOICE_IDLE, "已激活，开始对话");
    }
    mailbox.packets = static_cast<Packet *>(heap_caps_malloc(packet_count * sizeof(Packet), MALLOC_CAP_SPIRAM));
    if (!mailbox.packets || !speech_codecs()) return finish("无法初始化语音编解码");
    client = new(std::nothrow) Client({info.has_mqtt_config, info.has_websocket_config}, callbacks());
    if (!client || client->start() != ESP_OK) return finish("启动小智失败");
    deadline = now() + 15000;
}

static void listen(bool interrupted = false)
{
    if (cancelled()) return;
    const bool initial = state.voice == QG_VOICE_CONNECTING;
    if (!client->isConnected()) {
        if (!initial) finish("对话连接已断开");
        return;
    }
    if (initial) {
        if (client->openAudioChannel() != ESP_OK) return finish("无法打开语音通道");
    } else if (!client->isAudioChannelOpen()) {
        return finish("语音通道已关闭");
    }
    // Never ask the server for a new hello between turns. Keep the session,
    // transport and Opus allocations, but discard stale microphone samples.
    silence();
    if (!initial && (esp_opus_enc_reset(encoder) != ESP_AUDIO_ERR_OK ||
                     esp_opus_dec_reset(decoder) != ESP_AUDIO_ERR_OK ||
                     (converter && esp_ae_rate_cvt_reset(converter) != ESP_AE_ERR_OK)))
        return finish("音频重置失败，请重试");
    frame_samples = 0;
    playback = {};
    xSemaphoreTake(lock, portMAX_DELAY);
    mailbox.reset(true, interrupted);
    const bool failed = mailbox.flags != 0;
    xSemaphoreGive(lock);
    if (failed) return finish("对话连接已断开");
    if (cancelled()) return;
    if (client->sendStartListening(Client::ListeningMode::AutoStop) != ESP_OK)
        return finish("无法开始对话");
    if (cancelled()) return;
    if (!clock_on() || i2s_channel_enable(rx) != ESP_OK) return finish("麦克风不可用", true);
    rx_on = true;
    if (cancelled()) return silence();
    deadline = now() + 90000;
    voice(QG_VOICE_LISTENING, "正在听");
}

// Pause/interrupt must silence the hardware before waiting for the transport.
// Discard the old UDP queue and ignore late packets until the next STT.
static void suspend_voice(bool resume)
{
    const auto old = state.voice;
    if (!active || old == QG_VOICE_PAUSED) return;
    if (!client || old == QG_VOICE_CONNECTING || old == QG_VOICE_ACTIVATION)
        return finish(nullptr, true, true);
    silence();
    xSemaphoreTake(lock, portMAX_DELAY);
    mailbox.reset(false, false);
    xSemaphoreGive(lock);
    esp_err_t result = ESP_OK;
    if (old == QG_VOICE_LISTENING) result = client->sendStopListening();
    else if (!playback.until) result = client->sendAbortSpeaking(Client::AbortReason::None);
    if (result != ESP_OK) return finish(resume ? "无法打断，请重试" : nullptr, false, !resume);
    if (resume) return listen(true);
    deadline = now() + 30000; // Free an idle session unless explicitly resumed.
    voice(QG_VOICE_PAUSED, "点按继续，即可接着聊");
}

static void capture()
{
    size_t nread = 0;
    if (i2s_channel_read(rx, buf->io, sizeof(buf->io), &nread, 100) != ESP_OK ||
        nread != sizeof(buf->io)) return finish("麦克风读取失败", true);
    if (cancelled()) return;
    for (unsigned i = 0; i < chunk; ++i) buf->pcm[i] = buf->io[2*i];
    uint32_t n = 0;
    if (!convert(rate, 16000, buf->pcm, chunk, n)) return finish("录音转换失败", true);
    for (unsigned i = 0; i < n; ++i) {
        buf->frame[frame_samples++] = buf->converted[i];
        if (frame_samples != 960) continue;
        frame_samples = 0;
        esp_audio_enc_in_frame_t input = {};
        input.buffer = reinterpret_cast<uint8_t *>(buf->frame);
        input.len = sizeof(buf->frame);
        esp_audio_enc_out_frame_t output = {};
        output.buffer = buf->compressed;
        output.len = encoded_capacity;
        if (esp_opus_enc_process(encoder, &input, &output) != ESP_AUDIO_ERR_OK ||
            !output.encoded_bytes) return finish("语音编码失败", true);
        if (cancelled()) return;
        if (client->sendAudio(output.buffer, output.encoded_bytes) != ESP_OK)
            return finish("发送语音失败", true);
    }
}

static void voice_step()
{
    if (intent != NONE) return;
    if (state.voice == QG_VOICE_PAUSED) {
        if (!online || !client || !client->isConnected() || !client->isAudioChannelOpen() || now() >= deadline)
            finish(nullptr, false, true);
        return;
    }
    if (!online) return finish("网络已断开", true);
    if (now() > deadline && state.voice == QG_VOICE_LISTENING)
        return finish("暂未听到语音，点按继续", true, true);
    if (now() > deadline) return finish("等待超时，请重试", true);
    if (!client) return prepare();
    xSemaphoreTake(lock, portMAX_DELAY);
    const unsigned flags = mailbox.consume(state);
    unsigned len = 0;
    if (mailbox.used) {
        const auto &p = mailbox.packets[mailbox.read];
        len = p.size;
        memcpy(buf->compressed, p.data, len);
        mailbox.read = (mailbox.read + 1) % packet_count;
        --mailbox.used;
    }
    xSemaphoreGive(lock);
    if (flags & OVERFLOW) return finish("语音缓冲已满，请重试", true);
    if (flags & FAILED) return finish("小智服务异常，请重试");
    playback.observe(flags, now());
    if (playback.lost && !playback.until) return finish("对话连接已断开");
    if ((flags & STT) && state.voice != QG_VOICE_SPEAKING) {
        stop_input();
        deadline = now() + 30000;
        voice(QG_VOICE_THINKING, "正在思考");
    }
    if ((flags & TTS) || len) {
        stop_input();
        deadline = now() + 30000;
        voice(QG_VOICE_SPEAKING, "正在回答");
    }
    if (flags & END) stop_input();
    if (len) {
        esp_audio_dec_in_raw_t raw = {};
        raw.buffer = buf->compressed;
        raw.len = len;
        esp_audio_dec_out_frame_t frame = {};
        frame.buffer = reinterpret_cast<uint8_t *>(buf->pcm);
        frame.len = sizeof(buf->pcm);
        esp_audio_dec_info_t info = {};
        if (esp_opus_dec_decode(decoder, &raw, &frame, &info) != ESP_AUDIO_ERR_OK ||
            !frame.decoded_size || frame.decoded_size > sizeof(buf->pcm))
            return finish("回复解码失败", true);
        if (!write_pcm(buf->pcm, frame.decoded_size / 2)) return finish("语音播放失败", true);
        playback.wrote(now());
    } else if (playback.until) {
        if (!playback.drained(now())) return;
        if (playback.lost) return finish("对话连接已断开");
        if (!playback.replied) return finish("没有收到回复音频");
        listen();
    } else if (state.voice == QG_VOICE_CONNECTING) {
        listen();
    } else if (state.voice == QG_VOICE_LISTENING) {
        capture();
    }
}

static void handle(Command c)
{
    if (c.kind >= QG_MUSIC_SCAN && c.kind <= QG_MUSIC_STOP && c.music_generation != music_seen)
        return;
    switch (c.kind) {
    case QG_VOLUME:
        state.volume = uint8_t(std::clamp(c.value, 0, 100));
        if (state.audio_ready) {
            if (esp_codec_dev_set_out_vol(codec, state.volume) != ESP_CODEC_DEV_OK)
                ESP_LOGW(TAG, "Volume control failed");
            if (!state.volume && amp_on) {
                board_amp(false);
                amp_on = false;
            }
        }
        save_after = now() + 650;
        break;
    case QG_CHIME:
        chime();
        break;
    case QG_MUSIC_SCAN:
        if (!song) scan();
        break;
    case QG_MUSIC_PLAY_PAUSE:
        if (active) copy_text(state.music_status, "请先结束语音对话");
        else if (song) close_song("已暂停");
        else open_song();
        break;
    case QG_MUSIC_PREV:
    case QG_MUSIC_NEXT:
        if (active) break;
        if (!state.track) scan();
        if (state.track) {
            close_song("切换歌曲");
            const unsigned step = c.kind == QG_MUSIC_PREV ? state.tracks - 1 : 1;
            select_track((state.track - 1 + step) % state.tracks + 1);
            open_song();
        }
        break;
    case QG_MUSIC_SEEK:
        if (state.track && !active) {
            const bool resume = song;
            if (resume) close_song("定位中");
            state.progress = unsigned(std::clamp(c.value, 0, 999));
            resume_byte = 0;
            if (resume) open_song();
        }
        break;
    case QG_MUSIC_STOP:
        if (song) close_song("已停止");
        resume_byte = 0;
        state.progress = 0;
        break;
    default: break;
    }
}

static TaskHandle_t worker;
static void run(void *)
{
    // Restrict even error paths that log malformed payloads, redirects, MQTT
    // metadata or complete WebSocket upgrade headers (including Authorization).
    for (const char *tag : {"ESP_XIAOZHI_CHAT", "ESP_XIAOZHI_MQTT", "ESP_XIAOZHI_MCP",
             "ESP_XIAOZHI_WEBSOCKET", "esp_mcp_engine", "esp_mcp_mgr", "mqtt_client",
             "websocket_client", "transport_ws", "HTTP_CLIENT"})
        esp_log_level_set(tag, ESP_LOG_NONE);
    esp_log_level_set("ESP_XIAOZHI_INFO", ESP_LOG_WARN);
    state.volume = 48;
    nvs_handle_t nvs;
    if (nvs_open_from_partition("qg_prefs", "audio", NVS_READONLY, &nvs) == ESP_OK) {
        uint8_t vol;
        if (nvs_get_u8(nvs, "volume", &vol) == ESP_OK && vol <= 100) state.volume = vol;
        nvs_close(nvs);
    }
    buf = static_cast<Buffers *>(heap_caps_calloc(1, sizeof(Buffers), MALLOC_CAP_SPIRAM));
    state.audio_ready = buf && init_codec();
    if (state.audio_ready) {
        ESP_LOGI(TAG, "ES8311 probe + codec open OK, 24000 Hz, I2S idle, PA off, no mic reads");
        voice(QG_VOICE_IDLE, "开始对话");
    } else {
        ESP_LOGE(TAG, "ES8311 probe or codec initialization failed");
        copy_text(state.music_status, "音频设备不可用");
        voice(QG_VOICE_ERROR, "音频设备不可用");
    }
#ifdef QG_DIAGNOSTICS
    if (buf) diagnostic();
#endif
    for (;;) {
        const Intent request = intent.exchange(NONE);
        if (request == TALK) {
            if (!active) start_voice();
            else if (state.voice == QG_VOICE_PAUSED) {
                if (client && client->isConnected() && client->isAudioChannelOpen()) listen(true);
                else {
                    finish(nullptr, false, true);
                    start_voice();
                }
            } else if (state.voice == QG_VOICE_SPEAKING || state.voice == QG_VOICE_THINKING) {
                suspend_voice(true);
            }
        }
        if (request == PAUSE) suspend_voice(false);
        if (request == STOP || request == CLEAR) {
            if (request == CLEAR) {
                state.turn = 0;
                memset(state.question, 0, sizeof(state.question));
                memset(state.text, 0, sizeof(state.text));
            }
            if (active) finish(nullptr, true);
            else if (state.audio_ready) voice(QG_VOICE_IDLE, "开始对话");
        }
        Command command;
        const bool have_command = xQueueReceive(commands, &command, 0) == pdTRUE;
        const unsigned generation = music_generation.load();
        if (generation != music_seen) {
            // Uninstall invalidates queued play/seek commands as well as the
            // current player. Other audio commands are left intact.
            close_song("已停止");
            free(tracks);
            tracks = nullptr;
            state.tracks = 0;
            select_track(0);
            music_seen = generation;
        }
        if (have_command) handle(command);
        if (active) voice_step();
        else if (song) music_step();
        if (save_after && now() >= save_after) save_volume();
        publish();
        if (intent != NONE || music_seen != music_generation || uxQueueMessagesWaiting(commands)) continue;
        if (song || rx_on) continue; // DMA transfers pace the worker.
        unsigned wait = active ? (state.voice == QG_VOICE_PAUSED ? 200 : 10) : (save_after ? 100 : 0);
        ulTaskNotifyTake(pdTRUE, wait ? pdMS_TO_TICKS(wait) : portMAX_DELAY);
    }
}
} // namespace

bool qg_audio_init()
{
    if (worker) return true;
    lock = xSemaphoreCreateMutex();
    commands = xQueueCreate(12, sizeof(Command));
    if (lock && commands && xTaskCreate(run, "qg_audio", 36 * 1024, nullptr, 5, &worker) == pdPASS)
        return true;
    if (lock) vSemaphoreDelete(lock);
    if (commands) vQueueDelete(commands);
    lock = nullptr;
    commands = nullptr;
    return false;
}

void qg_audio_network(bool connected)
{
    if (online.exchange(connected) != connected && worker) xTaskNotifyGive(worker);
}

bool qg_audio_command(qg_audio_cmd_t command, int value)
{
    if (!worker) return false;
    // STOP cannot be dropped behind volume or seek events, even during TLS setup.
    if (command == QG_TALK) intent = TALK;
    else if (command == QG_PAUSE) intent = PAUSE;
    else if (command == QG_STOP) {
        if (value) intent = CLEAR;
        else if (intent != CLEAR) intent = STOP;
    }
    else if (command == QG_MUSIC_STOP && value) ++music_generation;
    else {
        Command c{command, value, music_generation.load()};
        if (!xQueueSend(commands, &c, 0)) return false;
    }
    xTaskNotifyGive(worker);
    return true;
}

void qg_audio_snapshot(qg_audio_state_t *out)
{
    if (!out) return;
    if (!lock) {
        *out = {};
        out->voice = QG_VOICE_ERROR;
        copy_text(out->status, "音频服务不可用");
        copy_text(out->music_status, out->status);
        return;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    *out = visible;
    xSemaphoreGive(lock);
}

bool qg_audio_sd_busy() { return sd_busy.load(); }
