// Run from the repository root after restoring the pinned esp_audio_codec package.
// c++ -std=c++17 -Wall -Wextra -Werror tests/test_mp3.cpp -o /tmp/qg-mp3 && /tmp/qg-mp3
#include "../main/voice/mp3_stream.hpp"
#include <algorithm>
#include <cassert>
#include <vector>

static void test_headers()
{
    const uint8_t m1[]{255,251,144,0}, m2[]{255,243,128,0}, m25[]{255,227,128,0};
    assert(mp3::frame_bytes(m1) == 417);
    assert(mp3::frame_bytes(m2) == 208);
    assert(mp3::frame_bytes(m25) == 417);
    for (int second = 0; second < 256; ++second) {
        for (int third = 0; third < 256; ++third) {
            uint8_t h[]{255, uint8_t(second), uint8_t(third), 0};
            assert(mp3::frame_bytes(h) <= 1441);
        }
    }
    FILE *f = tmpfile();
    assert(f);
    uint8_t tag[]{'I','D','3',4,0,16,0,0,1,1};
    assert(fwrite(tag, 1, 10, f) == 10);
    rewind(f);
    assert(mp3::first_byte(f) == 149);
    rewind(f);
    tag[6] = 255;
    assert(fwrite(tag, 1, 10, f) == 10);
    rewind(f);
    assert(mp3::first_byte(f) == -1);
    rewind(f);
    assert(fwrite(m1, 1, 4, f) == 4);
    rewind(f);
    uint8_t buf[2048];
    assert(mp3::read_frame(f, buf, sizeof(buf)) == -1);
    fclose(f);
}

static void test_seek()
{
    // Use the dependency's own fixture without bundling any music in firmware.
    FILE *f = fopen("components/esp_audio_codec/test_apps/audio_codec_test/main/test.mp3", "rb");
    assert(f && mp3::first_byte(f) == 0);
    rewind(f);
    uint8_t buf[2048];
    int bytes;
    std::vector<long> boundaries{0};
    while ((bytes = mp3::read_frame(f, buf, sizeof(buf))) > 0)
        boundaries.push_back(boundaries.back() + bytes);
    assert(bytes == 0 && boundaries.size() == 51 && boundaries.back() == 20688);

    for (int i = 0; i < 1000; ++i) {
        const long target = boundaries.back() * i / 1000;
        auto next = std::upper_bound(boundaries.begin(), boundaries.end(), target);
        assert(mp3::seek(f, 0, target, buf, sizeof(buf)));
        assert(ftell(f) == *(next - 1));
        assert(mp3::read_frame(f, buf, sizeof(buf)) == *next - *(next - 1));
        assert(ftell(f) == *next);
    }
    fclose(f);
}

int main()
{
    test_headers();
    test_seek();
    puts("MP3 headers, ID3, truncation and all 1000 seek positions passed");
}
