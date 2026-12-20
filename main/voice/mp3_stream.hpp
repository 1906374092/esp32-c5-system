#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace mp3 {
// MPEG-1, 2 and 2.5 Layer III, excluding free-format streams.
inline unsigned frame_bytes(const uint8_t *h)
{
    constexpr unsigned rates[]{44100, 48000, 32000};
    constexpr unsigned high[]{0,32,40,48,56,64,80,96,112,128,160,192,224,256,320};
    constexpr unsigned low[]{0,8,16,24,32,40,48,56,64,80,96,112,128,144,160};
    const unsigned version = (h[1] >> 3) & 3, br = h[2] >> 4, freq = (h[2] >> 2) & 3;
    if (h[0] != 255 || (h[1] & 0xe6) != 0xe2 || version == 1 || freq == 3 ||
        br == 0 || br == 15) return 0;
    unsigned hz = rates[freq] / (version == 3 ? 1 : version == 2 ? 2 : 4);
    return (version == 3 ? 144000 * high[br] : 72000 * low[br]) / hz + ((h[2] >> 1) & 1);
}

inline long first_byte(FILE *f)
{
    uint8_t tag[10];
    if (fread(tag, 1, sizeof(tag), f) != sizeof(tag)) return -1;
    if (memcmp(tag, "ID3", 3) != 0) return 0;
    if ((tag[6] | tag[7] | tag[8] | tag[9]) & 128) return -1;
    long bytes = (long(tag[6]) << 21) | (long(tag[7]) << 14) | (tag[8] << 7) | tag[9];
    return bytes + 10 + ((tag[3] == 4 && (tag[5] & 16)) ? 10 : 0);
}

// Return a complete compressed frame, zero on EOF, or -1 on corruption/I/O error.
// Seeking by byte position can land in the middle of an MP3 frame.
inline int read_frame(FILE *f, uint8_t *buf, unsigned limit, bool seeking = false)
{
    if (fread(buf, 1, 4, f) != 4) return ferror(f) ? -1 : 0;
    for (unsigned skip = 0; skip < 8192; ++skip) {
        const unsigned bytes = frame_bytes(buf);
        if (bytes >= 4 && bytes <= limit) {
            if (!seeking && skip == 0) {
                if (fread(buf + 4, 1, bytes - 4, f) != bytes - 4) return -1;
                return int(bytes);
            }
            // A compressed payload can resemble a sync word. Verify its next
            // boundary once after seeking, without lookahead on normal reads.
            const long pos = ftell(f);
            if (pos < 0) return -1;
            uint8_t next[4];
            if (fread(buf + 4, 1, bytes - 4, f) == bytes - 4) {
                const size_t n = fread(next, 1, sizeof(next), f);
                if ((!n && feof(f)) || (n == 4 &&
                    (frame_bytes(next) || !memcmp(next,"TAG",3) || !memcmp(next,"APET",4)))) {
                    if (n && fseek(f, -long(n), SEEK_CUR)) return -1;
                    return int(bytes);
                }
            }
            if (ferror(f) || fseek(f, pos, SEEK_SET)) return -1;
        }
        if (!skip && (!memcmp(buf, "TAG", 3) || !memcmp(buf, "APET", 4))) return 0;
        const int c = fgetc(f);
        if (c == EOF) return ferror(f) ? -1 : 0;
        memmove(buf, buf + 1, 3);
        buf[3] = uint8_t(c);
    }
    return -1;
}

// Position on the frame containing the requested byte, including the last frame.
// A legal Layer III frame occupies at most 1441 bytes. Start far enough back
// to reach a real header even when the requested byte is in compressed data.
inline bool seek(FILE *f, long first, long target, uint8_t *buf, unsigned limit)
{
    if (target < first || first < 0) return false;
    const long start = target - first > 2882 ? target - 2882 : first;
    if (fseek(f, start, SEEK_SET) != 0) return false;
    if (target == first) return true;
    long previous = -1;
    for (bool verify = true; ; verify = false) {
        const int bytes = read_frame(f, buf, limit, verify);
        if (bytes < 0) return false;
        if (!bytes) return previous >= 0 && !fseek(f, previous, SEEK_SET);
        const long end = ftell(f);
        if (end < bytes) return false;
        previous = end - bytes;
        if (end > target) return !fseek(f, previous, SEEK_SET);
    }
}
} // namespace mp3
