// All V4L2, codec, FAT and wallpaper work is serialized on one worker.
// LVGL is touched only by the GUI task. Neither side blocks on the other's I/O.
#include "qg_media.h"
#include "board.h"
#include "media/pixels.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <linux/videodev2.h>
#include "driver/ledc.h"
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_jpeg_enc.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_spiffs.h"
#include "esp_timer.h"
#include "esp_video_init.h"
#include "esp_video_device.h"
#include "esp_video_ioctl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define PHOTOS "/sdcard/photo"
#define CACHE "/sdcard/qiguang/cache"
#define WALL "/qwall"
#define SENSOR_W 240
#define SENSOR_H 320
#define SENSOR_BYTES (SENSOR_W * SENSOR_H * 2)
#define WALL_BYTES (480 * 320 * 2)
#define THUMB_BYTES (QG_THUMB_SIZE * QG_THUMB_SIZE * 2)
#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define TAG "media"

typedef struct { uint16_t *data; int w, h; } image_t;
typedef struct {
    lv_image_dsc_t desc;
    image_t pending;
    bool dirty;
} slot_t;
typedef struct {
    qg_media_mode_t mode;
    bool land;
    int index, w, h;
    uint32_t id;
} view_t;
typedef enum { IDLE, SHOT, DELETE_PHOTO, APPLY, RESET, CLEAR } action_t;

// Only this block and slot handoffs need the mutex. A slot owns its displayed
// buffer until the GUI takes the next one. The worker can only replace pending.
static SemaphoreHandle_t lock, stopped;
static TaskHandle_t worker;
static qg_media_state_t state;
static view_t wanted;
static slot_t frame, thumbs[QG_THUMBS], walls[2];
static image_t preview_spare;
// Native pixels follow the same handoff as the scaled LVGL image. The back
// buffer is reusable only after the GUI has taken its corresponding preview.
// A shutter transfers the visible raw buffer to the worker, without copying.
static image_t raw_visible, raw_back, shot;
static uint32_t shot_view, retry_view, wall_ticket;
static bool scan, pause_sd, paused;
static bool catalog_enabled = true;
static action_t action;
static int selection;
#define LOCK() xSemaphoreTake(lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(lock)

static void *pixels(size_t bytes)
{
    return heap_caps_aligned_alloc(16, bytes, PSRAM);
}

static void put(slot_t *slot, image_t image)
{
    free(slot->pending.data);
    slot->pending = image;
    slot->dirty = true;
}

static const lv_image_dsc_t *take(slot_t *slot)
{
    if (!worker) return NULL;
    LOCK();
    if (slot->dirty) {
        image_t img = slot->pending;
        if (slot == &frame && wanted.mode == MEDIA_CAMERA && img.data) {
            image_t retired = raw_visible;
            raw_visible = raw_back;
            raw_back = retired;
        }
        // Reuse the retired camera buffer. After warm-up preview needs no
        // per-frame PSRAM allocation and never overwrites pixels in use.
        if (slot == &frame && wanted.mode == MEDIA_CAMERA && !preview_spare.data &&
            img.data && img.w == slot->desc.header.w && img.h == slot->desc.header.h)
            preview_spare = (image_t){(uint16_t *)slot->desc.data, img.w, img.h};
        else free((void *)slot->desc.data);
        slot->desc = (lv_image_dsc_t) {
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                        .w = img.w, .h = img.h, .stride = img.w * 2 },
            .data = (const uint8_t *)img.data, .data_size = img.w * img.h * 2,
        };
        slot->pending = (image_t){0};
        slot->dirty = false;
    }
    UNLOCK();
    return slot->desc.data ? &slot->desc : NULL;
}

const lv_image_dsc_t *qg_media_frame(void) { return take(&frame); }
const lv_image_dsc_t *qg_media_wall(bool land) { return take(&walls[land]); }
const lv_image_dsc_t *qg_media_thumb(int i)
{
    return i >= 0 && i < QG_THUMBS ? take(&thumbs[i]) : NULL;
}

static bool current(view_t v)
{
    LOCK();
    bool match = wanted.id == v.id;
    UNLOCK();
    return match;
}

static void message(const char *text)
{
    snprintf(state.message, sizeof state.message, "%s", text);
    ++state.revision;
}

static void publish(view_t v, slot_t *slot, image_t img, image_t native)
{
    LOCK();
    if (v.id == wanted.id) {
        put(slot, img);
        if (native.data) raw_back = native;
        if (slot == &frame) {
            ++state.frame;
            if (v.mode == MEDIA_CAMERA && !state.camera_ready) {
                state.camera_ready = true;
                ++state.revision;
            }
        } else ++state.revision;
    } else {
        free(native.data);
        free(img.data);
    }
    UNLOCK();
}

static void release_preview_buffers(void)
{
    free(raw_visible.data);
    free(raw_back.data);
    free(preview_spare.data);
    raw_visible = raw_back = preview_spare = (image_t){0};
}

static void invalidate_images(void)
{
    ++wanted.id;
    release_preview_buffers();
    put(&frame, (image_t){0});
    for (int i = 0; i < QG_THUMBS; ++i) put(&thumbs[i], (image_t){0});
    ++state.frame;
    ++state.revision;
    state.camera_ready = false;
}

static image_t render_into(image_t src, int w, int h, int aspect_w, int aspect_h, uint16_t *reuse)
{
    if (!src.data || w < 1 || h < 1 || w > 480 || h > 480 || w*h > 480*320)
        return (image_t){0};
    image_t out = {reuse ? reuse : pixels(w * h * 2), w, h};
    if (!out.data) return (image_t){0};
    rect_t from = {0, 0, src.w, src.h};
    if (aspect_w && aspect_h) from = centered(src.w, src.h, aspect_w, aspect_h);
    rect_t to = centered(w, h, aspect_w ? aspect_w : src.w, aspect_h ? aspect_h : src.h);
    if (to.w != w || to.h != h) memset(out.data, 0, w * h * 2);
    scale565(src.data, src.w, from, out.data, out.w, to);
    return out;
}

static image_t render(image_t src, int w, int h, int aspect_w, int aspect_h)
{
    return render_into(src, w, h, aspect_w, aspect_h, NULL);
}

static struct {
    int fd;
    bool initialized, streaming;
    void *map[2];
    size_t len[2];
    int64_t started;
    int flip;
} cam = {.fd = -1};

static bool sensor_orientation(void)
{
    struct v4l2_ext_control flips[] = {
        {.id = V4L2_CID_HFLIP, .value = 0},
        {.id = V4L2_CID_VFLIP, .value = 0},
    };
    struct v4l2_ext_controls c = {
        .ctrl_class = V4L2_CTRL_CLASS_USER, .count = 2, .controls = flips,
    };
    return ioctl(cam.fd, VIDIOC_S_EXT_CTRLS, &c) == 0;
}

static void camera_close(void)
{
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (cam.streaming) ioctl(cam.fd, VIDIOC_STREAMOFF, &type);
    for (int i = 0; i < 2; ++i)
        if (cam.map[i]) munmap(cam.map[i], cam.len[i]);
    if (cam.fd >= 0) close(cam.fd);
    if (cam.initialized) esp_video_deinit_with_flags(ESP_VIDEO_INIT_FLAGS_SPI);
    memset(&cam, 0, sizeof cam);
    cam.fd = -1;
    LOCK();
    if (state.camera_ready) { state.camera_ready = false; ++state.revision; }
    UNLOCK();
}

// Pinout, PARLIO and sensor timing follow the Waveshare C5 Touch LCD 3.5 BSP.
// SCCB borrows the board bus, so deinit never destroys the touch/RTC bus.
static bool camera_open(void)
{
    esp_video_init_spi_config_t spi = {
        .sccb_config = {.init_sccb = false, .i2c_handle = board_i2c(), .freq = 100000},
        .intf = ESP_CAM_CTLR_SPI_CAM_INTF_PARLIO,
        .io_mode = ESP_CAM_CTLR_SPI_CAM_IO_MODE_2BIT,
        .spi_port = 1, .spi_cs_pin = GPIO_NUM_12, .spi_sclk_pin = GPIO_NUM_11,
        .spi_data0_io_pin = GPIO_NUM_0, .spi_data1_io_pin = GPIO_NUM_1,
        .spi_data2_io_pin = GPIO_NUM_NC, .spi_data3_io_pin = GPIO_NUM_NC,
        .reset_pin = GPIO_NUM_NC, .pwdn_pin = GPIO_NUM_NC,
        .xclk_source = ESP_CAM_SENSOR_XCLK_LEDC, .xclk_freq = 24000000,
        .xclk_pin = GPIO_NUM_NC,
#if CONFIG_CAMERA_XCLK_USE_LEDC
        .xclk_ledc_cfg = {.timer = LEDC_TIMER_0, .channel = LEDC_CHANNEL_0,
                          .clk_cfg = LEDC_AUTO_CLK},
#endif
    };
    esp_video_init_config_t cfg = {.spi = &spi};
    if (!spi.sccb_config.i2c_handle) return false;
    cam.initialized = true;
    if (esp_video_init_with_flags(&cfg, ESP_VIDEO_INIT_FLAGS_SPI) != ESP_OK) return false;
    cam.fd = open(ESP_VIDEO_SPI_DEVICE_NAME, O_RDWR);
    if (cam.fd < 0) return false;
    struct v4l2_format fmt = {
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .fmt.pix = {.width = SENSOR_W, .height = SENSOR_H, .pixelformat = V4L2_PIX_FMT_RGB565},
    };
    struct timeval t = {1, 0};
    struct v4l2_requestbuffers req = {
        .count = 2, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP,
    };
    if (ioctl(cam.fd, VIDIOC_S_FMT, &fmt) || fmt.fmt.pix.width != SENSOR_W ||
        fmt.fmt.pix.height != SENSOR_H || fmt.fmt.pix.pixelformat != V4L2_PIX_FMT_RGB565 ||
        ioctl(cam.fd, VIDIOC_S_DQBUF_TIMEOUT, &t) ||
        ioctl(cam.fd, VIDIOC_REQBUFS, &req) || req.count != 2) return false;
    for (int i = 0; i < 2; ++i) {
        struct v4l2_buffer b = {.type = req.type, .memory = req.memory, .index = i};
        if (ioctl(cam.fd, VIDIOC_QUERYBUF, &b) || b.length < SENSOR_BYTES) return false;
        void *map = mmap(NULL, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, cam.fd, b.m.offset);
        if (!map || map == MAP_FAILED) return false;
        cam.map[i] = map;
        cam.len[i] = b.length;
        if (ioctl(cam.fd, VIDIOC_QBUF, &b)) return false;
    }
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (!sensor_orientation() || ioctl(cam.fd, VIDIOC_STREAMON, &type))
        return false;
    cam.streaming = true;
    cam.started = esp_timer_get_time();
    ESP_LOGI(TAG, "BF3901 PARLIO RGB565 %dx%d", SENSOR_W, SENSOR_H);
    return sensor_orientation();
}

static bool preview(view_t v)
{
    struct v4l2_buffer b;
    for (int attempt = 0; ; ++attempt) {
        b = (struct v4l2_buffer){.type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP};
        if (ioctl(cam.fd, VIDIOC_DQBUF, &b) || b.index >= 2) return false;
        if ((b.flags & V4L2_BUF_FLAG_DONE) && b.bytesused >= SENSOR_BYTES) break;
        if (ioctl(cam.fd, VIDIOC_QBUF, &b) || attempt >= 3) return false;
    }
    // STREAMON can overwrite the sensor's initial flip registers twice.
    if (!cam.flip || (cam.flip == 1 && esp_timer_get_time() - cam.started >= 500000)) {
        bool ok = sensor_orientation();
        ++cam.flip;
        return !ioctl(cam.fd, VIDIOC_QBUF, &b) && ok;
    }
    LOCK();
    if (v.id != wanted.id || action == SHOT || (frame.dirty && frame.pending.data)) {
        UNLOCK();
        return !ioctl(cam.fd, VIDIOC_QBUF, &b);
    }
    image_t native = raw_back;
    raw_back = (image_t){0};
    uint16_t *reuse = preview_spare.data;
    preview_spare = (image_t){0};
    UNLOCK();
    if (!native.data) native.data = pixels(SENSOR_BYTES);
    native.w = v.land ? SENSOR_H : SENSOR_W;
    native.h = v.land ? SENSOR_W : SENSOR_H;
    if (native.data) {
        if (v.land) rotate565(cam.map[b.index], native.data, SENSOR_W, SENSOR_H);
        else memcpy(native.data, cam.map[b.index], SENSOR_BYTES);
    }
    if (ioctl(cam.fd, VIDIOC_QBUF, &b) || !native.data) {
        free(reuse);
        free(native.data);
        return false;
    }
    image_t img = render_into(native, v.w, v.h, 0, 0, reuse);
    if (!img.data) { free(native.data); return false; }
    publish(v, &frame, img, native);
    return true;
}

// Chunked I/O keeps LCD transfers moving on the shared SPI bus.
static bool transfer(int fd, void *bytes, size_t len, bool writing)
{
    uint8_t *p = bytes;
    while (len) {
        size_t chunk = len > 8192 ? 8192 : len;
        ssize_t n = writing ? write(fd, p, chunk) : read(fd, p, chunk);
        if (n <= 0) return false;
        len -= n;
        p += n;
    }
    return true;
}

static uint32_t crc(uint32_t seed, const void *data, size_t size)
{
    return esp_rom_crc32_le(seed, data, size);
}

typedef struct { char *path; time_t mtime; off_t bytes; } photo_t;
static photo_t *photos;
static int count, capacity;
static uint8_t *retry_jpg;
static int retry_size;

static bool is_photo(const char *name)
{
    const char *ext = strrchr(name, '.');
    return name[0] != '.' && ext && (!strcasecmp(ext, ".jpg") || !strcasecmp(ext, ".jpeg"));
}

static int newest_first(const void *a, const void *b)
{
    const photo_t *x = a, *y = b;
    if (x->mtime != y->mtime) return x->mtime > y->mtime ? -1 : 1;
    return strcmp(y->path, x->path);
}

static bool add_record(const char *path, const struct stat *st)
{
    if (count == capacity) {
        // Only PSRAM grows with the collection. Leave room for decoding.
        if (heap_caps_get_free_size(PSRAM) < 1024 * 1024) return false;
        photo_t *next = heap_caps_realloc(photos, (capacity + 128) * sizeof(photo_t), PSRAM);
        if (!next) return false;
        capacity += 128;
        photos = next;
    }
    char *copy = heap_caps_malloc(strlen(path) + 1, PSRAM);
    if (!copy) return false;
    strcpy(copy, path);
    photos[count++] = (photo_t){copy, st->st_mtime, st->st_size};
    return true;
}

static void forget_index(void)
{
    while (count) free(photos[--count].path);
    free(photos);
    photos = NULL;
    capacity = 0;
}

static bool scanning_allowed(void)
{
    LOCK();
    bool ok = catalog_enabled && !pause_sd && !scan;
    UNLOCK();
    return ok;
}

static const char *scan_files(void)
{
    forget_index();
    LOCK();
    bool enabled = catalog_enabled;
    UNLOCK();
    if (!enabled) return "";
    if (!board_sd_ready()) return "未插卡，仅可取景";
    if (mkdir(PHOTOS, 0775) && errno != EEXIST) return "无法打开相册";
    DIR *dir = opendir(PHOTOS);
    if (!dir) return "无法打开相册";
    const char *result = "";
    while (scanning_allowed()) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) result = "读取相册失败"; break; }
        // Interrupted captures remain .tmp and are never opened as photos.
        if (!is_photo(entry->d_name) || entry->d_type == DT_DIR) continue;
        char path[sizeof(PHOTOS) + sizeof(entry->d_name) + 1];
        snprintf(path, sizeof path, PHOTOS "/%s", entry->d_name);
        struct stat st;
        if (stat(path, &st) || !S_ISREG(st.st_mode)) continue;
        if (!add_record(path, &st)) { result = "内存不足，部分照片未显示"; break; }
        if (!(count % 24)) vTaskDelay(1);
    }
    closedir(dir);
    if (count > 1) qsort(photos, count, sizeof *photos, newest_first);
    ESP_LOGI(TAG, "indexed %d images", count);
    return result;
}

// Do not delete a replacement file if the card changed during confirmation.
static bool unchanged(int i)
{
    struct stat st;
    return i >= 0 && i < count && board_sd_ready() && !stat(photos[i].path, &st) &&
           S_ISREG(st.st_mode) && st.st_size == photos[i].bytes && st.st_mtime == photos[i].mtime;
}

static image_t decode_photo(int i)
{
    image_t img = {0};
    if (!unchanged(i) || photos[i].bytes < 4 || photos[i].bytes > 3 * 1024 * 1024) return img;
    int fd = open(photos[i].path, O_RDONLY);
    if (fd < 0) return img;
    int n = photos[i].bytes;
    uint8_t *in = pixels(n);
    bool read_ok = in && transfer(fd, in, n, false);
    close(fd);
    jpeg_dec_io_t io = {.inbuf = in, .inbuf_len = n};
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    jpeg_dec_handle_t dec = NULL;
    jpeg_dec_header_info_t head;
    if (!read_ok || in[0] != 0xff || in[1] != 0xd8 ||
        jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK ||
        jpeg_dec_parse_header(dec, &io, &head) != JPEG_ERR_OK ||
        !head.width || !head.height || head.width > 8192 || head.height > 8192) goto done;
    int w = head.width, h = head.height, div = 1;
    while (w * h > 800 * 600 && div < 8) {
        div *= 2;
        w = (head.width + 8 * div - 1) / (8 * div) * 8;
        h = (head.height + 8 * div - 1) / (8 * div) * 8;
    }
    if (div > 1) {
        if (w > head.width || h > head.height) goto done;
        jpeg_dec_close(dec);
        dec = NULL;
        io = (jpeg_dec_io_t){.inbuf = in, .inbuf_len = n};
        cfg.scale.width = w;
        cfg.scale.height = h;
        if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK ||
            jpeg_dec_parse_header(dec, &io, &head) != JPEG_ERR_OK) goto done;
    }
    int bytes = 0;
    if (jpeg_dec_get_outbuf_len(dec, &bytes) != JPEG_ERR_OK ||
        bytes < w * h * 2 || bytes > 2 * 1024 * 1024) goto done;
    io.outbuf = pixels(bytes);
    if (io.outbuf && jpeg_dec_process(dec, &io) == JPEG_ERR_OK)
        img = (image_t){(uint16_t *)io.outbuf, w, h};
    else free(io.outbuf);
done:
    if (dec) jpeg_dec_close(dec);
    free(in);
    return img;
}

static bool encode_shot(void)
{
    jpeg_enc_config_t cfg = DEFAULT_JPEG_ENC_CONFIG();
    cfg.width = shot.w;
    cfg.height = shot.h;
    cfg.src_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    cfg.subsampling = JPEG_SUBSAMPLE_422;
    cfg.quality = 88;
    jpeg_enc_handle_t enc = NULL;
    uint8_t *jpg = pixels(SENSOR_BYTES);
    int len = 0;
    bool ok = jpg && shot.data && jpeg_enc_open(&cfg, &enc) == JPEG_ERR_OK &&
        jpeg_enc_process(enc, (const uint8_t *)shot.data, SENSOR_BYTES,
                         jpg, SENSOR_BYTES, &len) == JPEG_ERR_OK &&
        len >= 4 && len <= SENSOR_BYTES && jpg[0] == 0xff && jpg[1] == 0xd8 &&
        jpg[len - 2] == 0xff && jpg[len - 1] == 0xd9;
    if (enc) jpeg_enc_close(enc);
    if (!ok) { free(jpg); return false; }
    retry_jpg = jpg;
    retry_size = len;
    return true;
}

// Choose a fresh name even with an invalid RTC, back-to-back captures or an
// interrupted earlier write. Never truncate an existing final or temp file.
static bool save_jpeg(void)
{
    struct tm now = {0};
    if (!board_rtc_read(&now)) {
        time_t ts = time(NULL);
        localtime_r(&ts, &now);
    }
    char stamp[24], final[72], tmp[72];
    if (!strftime(stamp, sizeof stamp, "%Y%m%d_%H%M%S", &now)) return false;
    int fd = -1;
    struct stat st;
    for (int suffix = 0; suffix < 1000; ++suffix) {
        snprintf(final, sizeof final, PHOTOS "/QG_%s_%03d.jpg", stamp, suffix);
        snprintf(tmp, sizeof tmp, PHOTOS "/QG_%s_%03d.tmp", stamp, suffix);
        if (!stat(final, &st)) continue;
        if (errno != ENOENT) return false;
        fd = open(tmp, O_CREAT | O_EXCL | O_WRONLY, 0664);
        if (fd >= 0) break;
        if (errno != EEXIST) return false;
    }
    if (fd < 0) return false;
    bool ok = transfer(fd, retry_jpg, retry_size, true) && !fsync(fd);
    int error = ok ? 0 : errno;
    if (close(fd) || !ok || rename(tmp, final)) {
        if (!error) error = errno;
        unlink(tmp);
        errno = error;
        return false;
    }
    ESP_LOGI(TAG, "JPEG committed, %d bytes", retry_size);
    free(retry_jpg);
    retry_jpg = NULL;
    if (stat(final, &st) || !add_record(final, &st)) {
        LOCK();
        scan = true;
        UNLOCK();
    } else {
        photo_t latest = photos[count - 1];
        memmove(photos + 1, photos, sizeof *photos * (count - 1));
        photos[0] = latest;
    }
    return true;
}

static uint32_t cache_key(int i)
{
    photo_t *p = &photos[i];
    uint32_t key = crc(0, p->path, strlen(p->path));
    key = crc(key, &p->mtime, sizeof p->mtime);
    return crc(key, &p->bytes, sizeof p->bytes);
}

static void cache_name(char *path, int i)
{
    snprintf(path, 64, CACHE "/t%08" PRIx32 ".bin", cache_key(i));
}

static bool clear_cache(void)
{
    DIR *dir = opendir(CACHE);
    if (!dir) return errno == ENOENT;
    bool ok = true;
    struct dirent *e;
    while ((e = readdir(dir)) != NULL) {
        const char *s = e->d_name;
        if (strlen(s) != 13 || s[0] != 't' || strcmp(s + 9, ".bin") ||
            strspn(s + 1, "0123456789abcdef") != 8 || e->d_type == DT_DIR) continue;
        char path[64];
        snprintf(path, sizeof path, CACHE "/%.13s", s);
        if (unlink(path)) ok = false;
    }
    closedir(dir);
    return ok;
}

static image_t thumbnail(int i)
{
    char path[64];
    cache_name(path, i);
    uint32_t digest;
    int fd = open(path, O_RDONLY);
    if (fd >= 0) {
        uint16_t *buf = pixels(THUMB_BYTES);
        bool ok = buf && transfer(fd, &digest, sizeof digest, false) &&
            transfer(fd, buf, THUMB_BYTES, false) && digest == crc(cache_key(i), buf, THUMB_BYTES);
        close(fd);
        if (ok) return (image_t){buf, QG_THUMB_SIZE, QG_THUMB_SIZE};
        free(buf);
    }
    image_t src = decode_photo(i);
    image_t thumb = render(src, QG_THUMB_SIZE, QG_THUMB_SIZE, 1, 1);
    free(src.data);
    if (!thumb.data || !scanning_allowed()) return thumb;
    mkdir("/sdcard/qiguang", 0775);
    mkdir(CACHE, 0775);
    fd = open(path, O_CREAT | O_TRUNC | O_WRONLY, 0664);
    if (fd >= 0) {
        digest = crc(cache_key(i), thumb.data, THUMB_BYTES);
        bool ok = transfer(fd, &digest, sizeof digest, true) &&
                  transfer(fd, thumb.data, THUMB_BYTES, true);
        if (close(fd) || !ok) unlink(path);
    }
    return thumb;
}

static bool remove_photo(int i)
{
    if (!unchanged(i) || unlink(photos[i].path)) return false;
    char path[64];
    cache_name(path, i);
    unlink(path);
    free(photos[i].path);
    --count;
    memmove(photos + i, photos + i + 1, (count - i) * sizeof *photos);
    return true;
}

// Two slots live exclusively on the internal qg_wall partition. The previous
// slot remains bootable until the entire replacement has been read back. An
// empty record means the built-in wallpaper was explicitly restored.
typedef struct { uint32_t magic, sequence, size, digest; } wall_header_t;
static const char *wall_path[] = {WALL "/a", WALL "/b"};
static int wall_active = -1;
static uint32_t wall_sequence;
static bool wall_mounted;

static uint32_t wall_crc(wall_header_t h, image_t pair[2])
{
    uint32_t value = crc(0, &h, offsetof(wall_header_t, digest));
    if (h.size) {
        value = crc(value, pair[0].data, WALL_BYTES);
        value = crc(value, pair[1].data, WALL_BYTES);
    }
    return value;
}

static bool read_wall(int slot, wall_header_t *h, image_t pair[2])
{
    int fd = open(wall_path[slot], O_RDONLY);
    if (fd < 0) return false;
    bool ok = transfer(fd, h, sizeof *h, false) && h->magic == 0x51475731 && h->sequence &&
              (h->size == 0 || h->size == 2 * WALL_BYTES);
    if (ok && h->size) {
        pair[0] = (image_t){pixels(WALL_BYTES), 320, 480};
        pair[1] = (image_t){pixels(WALL_BYTES), 480, 320};
        ok = pair[0].data && pair[1].data && transfer(fd, pair[0].data, WALL_BYTES, false) &&
             transfer(fd, pair[1].data, WALL_BYTES, false);
    }
    close(fd);
    if (!ok || h->digest != wall_crc(*h, pair)) {
        free(pair[0].data);
        free(pair[1].data);
        return false;
    }
    return true;
}

static void install_wall(int slot, wall_header_t h, image_t pair[2])
{
    wall_active = slot;
    wall_sequence = h.sequence;
    LOCK();
    put(&walls[0], pair[0]);
    put(&walls[1], pair[1]);
    state.has_wall = h.size != 0;
    ++state.wall_revision;
    ++state.revision;
    UNLOCK();
}

static void load_wall(void)
{
    esp_vfs_spiffs_conf_t conf = {
        .base_path = WALL, .partition_label = "qg_wall", .max_files = 2,
        .format_if_mount_failed = true, // this private internal partition only
    };
    wall_mounted = esp_vfs_spiffs_register(&conf) == ESP_OK;
    if (!wall_mounted) { ESP_LOGW(TAG, "wall storage unavailable"); return; }
    for (int slot = 0; slot < 2; ++slot) {
        wall_header_t h;
        image_t pair[2] = {0};
        if (!read_wall(slot, &h, pair)) continue;
        if (h.sequence > wall_sequence) install_wall(slot, h, pair);
        else { free(pair[0].data); free(pair[1].data); }
    }
}

static bool save_wall(int index, bool clear)
{
    if (!wall_mounted) return false;
    if (clear && wall_active < 0) return true;
    int slot = wall_active == 0 ? 1 : 0;
    image_t pair[2] = {0};
    if (!clear) {
        image_t src = decode_photo(index);
        pair[0] = render(src, 320, 480, 320, 480);
        pair[1] = render(src, 480, 320, 480, 320);
        free(src.data);
        if (!pair[0].data || !pair[1].data) {
            free(pair[0].data); free(pair[1].data);
            return false;
        }
    }
    wall_header_t h = {0x51475731, wall_sequence + 1, clear ? 0 : 2 * WALL_BYTES, 0};
    h.digest = wall_crc(h, pair);
    int fd = open(wall_path[slot], O_CREAT | O_TRUNC | O_WRONLY, 0600);
    bool ok = fd >= 0 && transfer(fd, &h, sizeof h, true);
    if (ok && !clear)
        ok = transfer(fd, pair[0].data, WALL_BYTES, true) &&
             transfer(fd, pair[1].data, WALL_BYTES, true);
    if (fd >= 0 && (fsync(fd) || !ok)) ok = false;
    if (fd >= 0 && close(fd)) ok = false;
    free(pair[0].data);
    free(pair[1].data);
    image_t verify[2] = {0};
    wall_header_t check;
    if (!ok || !read_wall(slot, &check, verify)) {
        unlink(wall_path[slot]);
        return false;
    }
    if (memcmp(&h, &check, sizeof h)) {
        free(verify[0].data); free(verify[1].data);
        return false;
    }
    install_wall(slot, check, verify);
    if (clear) unlink(wall_path[!slot]);
    return true;
}

static void show_selection(view_t v)
{
    if (v.mode == MEDIA_OFF || !board_sd_ready() || !scanning_allowed()) return;
    bool failed = false;
    if (v.mode == MEDIA_GRID || v.mode == MEDIA_CAMERA) {
        int n = v.mode == MEDIA_GRID ? QG_THUMBS : 1;
        int first = v.mode == MEDIA_GRID ? v.index : 0;
        for (int slot = 0; slot < n && first + slot < count; ++slot) {
            if (!current(v) || !scanning_allowed()) return;
            image_t img = thumbnail(first + slot);
            if (img.data) publish(v, &thumbs[slot], img, (image_t){0});
            else failed = true;
        }
    } else if (v.index < count) {
        image_t src = decode_photo(v.index);
        int w = v.mode == MEDIA_CROP ? (v.land ? 480 : 320) : 0;
        int h = v.mode == MEDIA_CROP ? (v.land ? 320 : 480) : 0;
        image_t img = render(src, v.w, v.h, w, h);
        free(src.data);
        if (img.data) publish(v, &frame, img, (image_t){0});
        else failed = true;
    }
    if (failed && v.mode != MEDIA_CAMERA) {
        LOCK();
        if (v.id == wanted.id) message(v.mode == MEDIA_GRID ? "部分照片无法读取" : "照片损坏或格式不支持");
        UNLOCK();
    }
}

static const char *run_action(action_t job, int index, bool *changed, bool *wall_ok)
{
    *changed = false;
    if (job == RESET) {
        *wall_ok = save_wall(-1, true);
        return *wall_ok ? "已恢复内置壁纸" : "壁纸恢复失败";
    }
    if (job == SHOT) {
        if (retry_view != shot_view) {
            free(retry_jpg);
            retry_jpg = NULL;
        }
        retry_view = shot_view;
        bool encoded = retry_jpg || encode_shot();
        free(shot.data);
        shot = (image_t){0};
        if (!encoded) return "照片编码失败";
        // As soon as encoding finishes the saved image has independent storage.
        LOCK();
        bool leave = wanted.mode != MEDIA_CAMERA;
        UNLOCK();
        if (leave) camera_close();
        // The mount guard blocks new jobs while quiesce drains this one.
        // It is safe to finish a previously accepted capture before unmount.
        if (!save_jpeg()) {
            // FAT consumes whole clusters. Reclaim only our own regenerable
            // thumbnails, then retry once without modifying any originals.
            if (errno != ENOSPC || !clear_cache() || !save_jpeg())
                return errno == ENOSPC ? "卡已满，点快门重试" : "保存失败，点快门重试";
        }
        *changed = true;
        return "照片已保存";
    }
    if (!board_sd_ready()) return "未插卡";
    if (job == CLEAR) return clear_cache() ? "缩略图缓存已清理" : "清理失败";
    if (!unchanged(index)) return "照片已变更，请刷新";
    if (job == APPLY) {
        *wall_ok = save_wall(index, false);
        return *wall_ok ? "壁纸已应用" : "壁纸保存失败";
    }
    if (job == DELETE_PHOTO && remove_photo(index)) {
        *changed = true;
        return "照片已删除";
    }
    return "删除失败";
}

#ifdef QG_DIAGNOSTICS
// Diagnostic images are synthetic red/blue bars. Only the file atomically created
// here may be deleted. The catalog is private to this worker until the test ends.
static void test_jpeg_sd(void)
{
    static bool tested;
    if(tested || !board_sd_ready() || shot.data || retry_jpg) return;
    tested=true;
    int passed=0;
    for(int k=0;k<20;k++){
        int w=k<10?320:240,h=k<10?240:320;
        uint16_t *rgb=pixels(SENSOR_BYTES);
        if(!rgb) break;
        for(int n=0;n<w*h;n++)rgb[n]=(n%w<w/2)?0xf800:0x001f;
        shot=(image_t){rgb,w,h};
        bool ok=encode_shot();
        free(shot.data);shot=(image_t){0};
        if(!ok) break;
        char path[56];
        snprintf(path,sizeof path,"/sdcard/QG%06lX.TMP",(unsigned long)(esp_timer_get_time()&0xffffff));
        int fd=open(path,O_CREAT|O_EXCL|O_WRONLY,0600);
        ok=fd>=0 && transfer(fd,retry_jpg,retry_size,true) && !fsync(fd);
        if(fd>=0 && close(fd))ok=false;
        free(retry_jpg);retry_jpg=NULL;retry_size=0;
        struct stat st;
        if(ok && !stat(path,&st) && add_record(path,&st)){
            image_t back=decode_photo(count-1);
            ok=back.data && back.w==w && back.h==h &&
                (back.data[w*8+16]&0xf800)>0xe000 &&
                (back.data[w*8+w-16]&0x1f)>26;
            free(back.data);free(photos[--count].path);
        }else ok=false;
        if(fd>=0 && unlink(path))ok=false;
        if(!ok)break;
        ++passed;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    ESP_LOGI(TAG,"synthetic JPEG -> TF -> RGB565 and cleanup %d/20, stack_min=%u",
             passed,(unsigned)uxTaskGetStackHighWaterMark(NULL));
}
#endif

static void media_worker(void *unused)
{
    load_wall();
    uint32_t shown = 0;
    for (;;) {
        LOCK();
        view_t v = wanted;
        int i = selection;
        action_t job = action;
        action = IDLE;
        bool stop = pause_sd && !paused && job == IDLE;
        bool refresh = scan && !pause_sd && job == IDLE;
        if (refresh) {
            scan = false;
            state.busy = true;
            ++state.revision;
        }
        UNLOCK();

        if (v.mode != MEDIA_CAMERA && job != SHOT) {
            if (cam.initialized) camera_close();
            free(retry_jpg);
            retry_jpg = NULL;
        }
        if (job != IDLE || refresh) {
            bool changed = refresh, wall_ok = false;
            const char *msg = refresh ? scan_files() : run_action(job, i, &changed, &wall_ok);
#ifdef QG_DIAGNOSTICS
            if(refresh) test_jpeg_sd();
#endif
            LOCK();
            if (job == RESET || job == APPLY) {
                state.wall_result = wall_ticket;
                state.wall_success = wall_ok;
            }
            if (changed) {
                ++state.catalog_version;
                state.count = count;
                invalidate_images();
            }
            state.busy = false;
            message(msg);
            UNLOCK();
            continue;
        }
        if (stop) {
            forget_index();
            free(retry_jpg);
            retry_jpg = NULL;
            LOCK();
            if (pause_sd) {
                paused = true;
                ++state.catalog_version;
                state.count = 0;
                invalidate_images();
                message("存储卡已停用");
                xSemaphoreGive(stopped);
            }
            UNLOCK();
            continue;
        }
        bool fresh = shown != v.id;
        if (fresh) {
            shown = v.id;
            show_selection(v);
        }
        if (!current(v)) continue;
        if (v.mode == MEDIA_CAMERA && (fresh || cam.streaming)) {
            int64_t start = esp_timer_get_time();
            if ((!cam.streaming && !camera_open()) || !preview(v)) {
                ESP_LOGW(TAG, "BF3901 unavailable or frame timed out");
                camera_close();
                LOCK();
                if (wanted.id == v.id) {
                    release_preview_buffers();
                    put(&frame, (image_t){0});
                    ++state.frame;
                    message("请检查摄像头连接");
                }
                UNLOCK();
                continue;
            }
            // Sensor runs at 20 Hz. Limit display traffic to about 10 Hz,
            // without delaying shutter events, navigation or card removal.
            int ms = 100 - (int)((esp_timer_get_time() - start) / 1000);
            if (ms > 0) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms));
        } else {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        }
    }
}

void qg_media_enable(bool enabled)
{
    if (!worker) { catalog_enabled = enabled; return; }
    LOCK();
    bool changed = catalog_enabled != enabled;
    catalog_enabled = enabled;
    if (changed) {
        scan = true;
        invalidate_images();
    }
    UNLOCK();
    if (changed) xTaskNotifyGive(worker);
}

void qg_media_init(void)
{
    if (worker) return;
    lock = xSemaphoreCreateMutex();
    stopped = xSemaphoreCreateBinary();
    wanted.id = 1;
    scan = catalog_enabled;
    if (!lock || !stopped || xTaskCreate(media_worker, "qg_media", 8192, NULL, 3, &worker) != pdPASS) {
        if (lock) vSemaphoreDelete(lock);
        if (stopped) vSemaphoreDelete(stopped);
        lock = stopped = NULL;
        worker = NULL;
        message("媒体服务启动失败");
        ESP_LOGE(TAG, "worker allocation failed");
    }
}

void qg_media_state(qg_media_state_t *out)
{
    if (!out) return;
    if (!worker) { *out = state; return; }
    LOCK();
    *out = state;
    UNLOCK();
}

void qg_media_view(qg_media_mode_t mode, bool land, int index, int w, int h)
{
    if (!worker) return;
    if (index < 0) index = 0;
    if (mode == MEDIA_OFF || mode == MEDIA_GRID) w = h = 0;
    else if (w <= 0 || h <= 0 || w > 480 || h > 480 || w * h > 480 * 320) return;
    LOCK();
    if (wanted.mode == mode && wanted.land == land && wanted.index == index &&
        wanted.w == w && wanted.h == h) { UNLOCK(); return; }
    wanted = (view_t){mode, land, index, w, h, wanted.id};
    invalidate_images();
    if (!state.busy) {
        const char *text = "";
        if (mode != MEDIA_OFF && (!board_sd_ready() || pause_sd))
            text = mode == MEDIA_CAMERA ? "未插卡，仅可取景" : "未插卡";
        message(text);
    }
    UNLOCK();
    xTaskNotifyGive(worker);
}

static uint32_t request(action_t job, int index, uint32_t version)
{
    if (!worker) return 0;
    LOCK();
    uint32_t ticket = 1;
    bool ok = !state.busy && !scan && !pause_sd && (!version || version == state.catalog_version);
    if (ok && job == SHOT &&
        (wanted.mode != MEDIA_CAMERA || !state.camera_ready || !raw_visible.data)) ok = false;
    if (ok && (job == DELETE_PHOTO || job == APPLY) &&
        (index < 0 || index >= state.count || index != wanted.index ||
         (wanted.mode != MEDIA_PHOTO && wanted.mode != MEDIA_CROP))) ok = false;
    if (ok && job != RESET && !board_sd_ready()) {
        message("未插卡，无法保存");
        ok = false;
    }
    if (ok) {
        if (job == SHOT) {
            shot = raw_visible;
            shot_view = wanted.id;
            raw_visible = (image_t){0};
        } else if (job == APPLY || job == RESET) {
            if (!++wall_ticket) ++wall_ticket;
            ticket = wall_ticket;
        }
        selection = index;
        action = job;
        state.busy = true;
        message(job == SHOT ? "正在保存" : "处理中");
    }
    UNLOCK();
    if (ok) xTaskNotifyGive(worker);
    return ok ? ticket : 0;
}

bool qg_media_capture(void)         { return request(SHOT, 0, 0); }
bool qg_media_delete(int i)        { return request(DELETE_PHOTO, i, 0); }
bool qg_media_apply_wall(int i)    { return request(APPLY, i, 0); }
bool qg_media_reset_wall(void)     { return request(RESET, 0, 0); }
bool qg_media_clear_cache(void)    { return request(CLEAR, 0, 0); }
bool qg_media_delete_checked(int i, uint32_t version)
{
    return version && request(DELETE_PHOTO, i, version);
}

uint32_t qg_media_submit_wall(int i, uint32_t version)
{
    if (i == -1) return request(RESET, 0, 0);
    return i >= 0 && version ? request(APPLY, i, version) : 0;
}

void qg_media_rescan(void)
{
    if (!worker) return;
    LOCK();
    scan = true;
    pause_sd = paused = false;
    invalidate_images();
    UNLOCK();
    xTaskNotifyGive(worker);
}

bool qg_media_quiesce(uint32_t timeout_ms)
{
    if (!worker) return true;
    LOCK();
    if (paused) { UNLOCK(); return true; }
    xSemaphoreTake(stopped, 0);
    pause_sd = true;
    scan = false;
    UNLOCK();
    xTaskNotifyGive(worker);
    return xSemaphoreTake(stopped, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}
