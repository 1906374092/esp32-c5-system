// Waveshare ESP32-C5-Touch-LCD-3.5-C. Register sequences and wiring checked
// against waveshareteam/ESP32-C5-Touch-LCD-3.5 @ a39067a9, examples/factory.
#include "board.h"
#include "lvgl.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_memory_utils.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

#define TAG "board"
#define HOST SPI2_HOST
enum { LCD_CS = 8, TF_CS = 9 };
enum { EXIO_DIR = 0x02, EXIO_OUT = 0x03, EXIO_IN = 0x04, EXIO_PWM = 0x05 };
enum { PORTRAIT_W = 320, PORTRAIT_H = 480, SPI_MAX_BYTES = 32768 };

static i2c_master_bus_handle_t i2c;
static i2c_master_dev_handle_t exio, touch, pmu, rtc;
static esp_lcd_panel_io_handle_t lcd;
static SemaphoreHandle_t spi_lock;
static bool in_flight;
static bool landscape;

static esp_err_t add_device(uint8_t address, i2c_master_dev_handle_t *dev)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = 400000,
    };
    esp_err_t err = i2c_master_probe(i2c, address, 50);
    if (err == ESP_OK) err = i2c_master_bus_add_device(i2c, &cfg, dev);
    if (err != ESP_OK) ESP_LOGW(TAG, "I2C 0x%02x unavailable (%s)", address, esp_err_to_name(err));
    return err;
}

static esp_err_t reg_write(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t value)
{
    const uint8_t tx[] = {reg, value};
    return i2c_master_transmit(dev, tx, sizeof(tx), 50);
}

static esp_err_t reg_read(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *data, size_t len)
{
    return i2c_master_transmit_receive(dev, &reg, 1, data, len, 50);
}

static esp_err_t power_init(void)
{
    uint8_t id, pwm, detect;
    ESP_RETURN_ON_ERROR(add_device(0x34, &pmu), TAG, "AXP2101");
    ESP_RETURN_ON_ERROR(reg_read(pmu, 0x03, &id, 1), TAG, "AXP2101 ID");
    ESP_RETURN_ON_FALSE(id == 0x4A, ESP_ERR_INVALID_RESPONSE, TAG, "Unexpected PMU 0x%02x", id);

    // Factory low-brightness flicker workaround. Preserve all other rails,
    // charge parameters and protection settings.
    ESP_RETURN_ON_ERROR(reg_read(pmu, 0x81, &pwm, 1), TAG, "DC1 mode");
    if (!(pwm & 4)) {
        ESP_RETURN_ON_ERROR(reg_write(pmu, 0x81, pwm | 4), TAG, "DC1 PWM");
        ESP_RETURN_ON_ERROR(reg_read(pmu, 0x81, &pwm, 1), TAG, "DC1 readback");
        ESP_RETURN_ON_FALSE(pwm & 4, ESP_ERR_INVALID_RESPONSE, TAG, "DC1 PWM not set");
    }
    ESP_RETURN_ON_ERROR(reg_read(pmu, 0x68, &detect, 1), TAG, "Battery detection");
    return (detect & 1) ? ESP_OK : reg_write(pmu, 0x68, detect | 1);
}

int board_battery_percent(void)
{
    uint8_t status, percent;
    if (!pmu || reg_read(pmu, 0x00, &status, 1) != ESP_OK || !(status & 8) ||
        reg_read(pmu, 0xA4, &percent, 1) != ESP_OK || percent > 100) return -1;
    return percent;
}

// AXP2101 STATUS1.VBUS_GOOD and STATUS2.VBUS_NOT_PRESENT. Full batteries stop charging.
bool board_external_power(void)
{
    uint8_t status[2];
    return pmu && reg_read(pmu,0,status,2)==ESP_OK && (status[0]&32) && !(status[1]&8);
}

bool board_charging(void)
{
    // AXP2101 STATUS2, charging direction, as used by XPowersAXP2101::isCharging.
    uint8_t status;
    return pmu && reg_read(pmu, 0x01, &status, 1) == ESP_OK && (status >> 5) == 1;
}

bool board_rtc_read(struct tm *out)
{
    uint8_t ctrl, t[7];
    if (!out || !rtc || reg_read(rtc, 0, &ctrl, 1) != ESP_OK || (ctrl & 0x20) ||
        reg_read(rtc, 0x04, t, sizeof(t)) != ESP_OK || (t[0] & 0x80)) return false;
    const bool twelve = ctrl & 0x02;
    const bool pm = t[2] & 0x20;
    t[1] &= 0x7F;
    t[2] &= twelve ? 0x1F : 0x3F;
    t[3] &= 0x3F;
    t[4] &= 7;
    t[5] &= 0x1F;
    for (size_t i = 0; i < sizeof(t); i++) {
        if ((t[i] & 15) > 9 || (t[i] >> 4) > 9) return false;
        t[i] = (t[i] >> 4) * 10 + (t[i] & 15);
    }
    if (twelve) {
        if (t[2] < 1 || t[2] > 12) return false;
        t[2] = t[2] % 12 + (pm ? 12 : 0);
    }
    if (t[0] > 59 || t[1] > 59 || t[2] > 23 || t[4] > 6 || !t[5] || t[5] > 12) return false;
    static const uint8_t days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    const int leap_day = (t[5] == 2 && t[6] % 4 == 0); // 2000–2099
    if (!t[3] || t[3] > days[t[5]-1] + leap_day) return false;
    *out = (struct tm){
        .tm_year = 100 + t[6], .tm_mon = t[5] - 1, .tm_mday = t[3], .tm_wday = t[4],
        .tm_hour = t[2], .tm_min = t[1], .tm_sec = t[0], .tm_isdst = -1,
    };
    return true;
}

#ifdef QG_PULSE_TEST
static int last_duty=-1;
int board_pwm_sent(void){return last_duty;}
int board_pwm_test(void){
    uint8_t raw;
    return exio&&reg_read(exio,EXIO_PWM,&raw,1)==ESP_OK?raw:-1;
}
#endif

void board_brightness(uint8_t percent)
{
    if (!exio) return;
    if (percent > 100) percent = 100;
    esp_err_t err = reg_write(exio, EXIO_PWM, percent * 255U / 100);
#ifdef QG_PULSE_TEST
    last_duty=err==ESP_OK?(int)(percent*255U/100):-1;
#endif
    if (err != ESP_OK) ESP_LOGW(TAG, "Backlight PWM: %s", esp_err_to_name(err));
}

// BOOT is an active-low strap. PWR is inverted by T3 onto CH32V003 EXIO6,
// already configured as an input alongside the reset and amplifier outputs.
enum { BUTTON_BOOT=GPIO_NUM_28, BUTTON_POWER_MASK=1u<<6, BUTTON_POLL_MS=20 };
typedef struct { uint32_t when; qg_button_event_t event; } button_msg_t;
static QueueHandle_t button_events;
static unsigned button_hold=600;

static uint32_t button_ms(void){return (uint32_t)(esp_timer_get_time()/1000);}

void board_button_hold_ms(unsigned ms)
{
    __atomic_store_n(&button_hold,qg_button_hold(ms),__ATOMIC_RELAXED);
}

qg_button_event_t board_button_next(void)
{
    button_msg_t msg;
    while(button_events && xQueueReceive(button_events,&msg,0)==pdTRUE){
        // Never replay a stale voice or power action after a long UI stall.
        if(button_ms()-msg.when<1500)return msg.event;
    }
    return QG_BTN_NONE;
}

static void IRAM_ATTR button_edge(void *arg)
{
    BaseType_t wake=pdFALSE;
    vTaskNotifyGiveFromISR((TaskHandle_t)arg,&wake);
    if(wake)portYIELD_FROM_ISR();
}

static void button_sample(qg_button_state_t *key,bool boot,bool pressed,uint32_t now)
{
    unsigned hold=__atomic_load_n(&button_hold,__ATOMIC_RELAXED);
    button_msg_t msg={now,qg_button_sample(key,boot,pressed,now,hold)};
    if(msg.event!=QG_BTN_NONE)xQueueSend(button_events,&msg,0);
}

static void button_task(void *unused)
{
    (void)unused;
    qg_button_state_t boot={0},power={0};
    uint32_t poll=button_ms()-BUTTON_POLL_MS;
    for(;;){
        uint32_t now=button_ms();
        button_sample(&boot,true,gpio_get_level(BUTTON_BOOT)==0,now);
        if(now-poll>=BUTTON_POLL_MS){
            poll=now;
            // IDF serializes the combined write/read with touch and audio.
            // A failed sample must not act like a release or complete a click.
            uint8_t reg=EXIO_IN,level;
            if(i2c_master_transmit_receive(exio,&reg,1,&level,1,8)==ESP_OK)
                button_sample(&power,false,(level&BUTTON_POWER_MASK)!=0,button_ms());
            else power=(qg_button_state_t){0};
        }
        uint32_t elapsed=button_ms()-poll;
        uint32_t wait=elapsed<BUTTON_POLL_MS?BUTTON_POLL_MS-elapsed:1;
        TickType_t ticks=pdMS_TO_TICKS(wait);
        ulTaskNotifyTake(pdTRUE,ticks?ticks:1);
    }
}

esp_err_t board_buttons_init(void)
{
    if(!exio || button_events)return ESP_ERR_INVALID_STATE;
    const gpio_config_t input={
        .pin_bit_mask=1ULL<<BUTTON_BOOT, .mode=GPIO_MODE_INPUT,
        .pull_up_en=GPIO_PULLUP_ENABLE, .intr_type=GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&input),TAG,"BOOT input");
    button_events=xQueueCreate(8,sizeof(button_msg_t));
    if(!button_events)return ESP_ERR_NO_MEM;
    TaskHandle_t task=NULL;
    if(xTaskCreate(button_task,"qg_keys",3072,NULL,6,&task)!=pdPASS){
        vQueueDelete(button_events);
        button_events=NULL;
        return ESP_ERR_NO_MEM;
    }
    // The camera can already own the global GPIO ISR service. Periodic
    // sampling remains available if no interrupt slot is free.
    esp_err_t err=gpio_install_isr_service(0);
    if(err==ESP_OK || err==ESP_ERR_INVALID_STATE)err=gpio_isr_handler_add(BUTTON_BOOT,button_edge,task);
    if(err==ESP_OK)err=gpio_set_intr_type(BUTTON_BOOT,GPIO_INTR_ANYEDGE);
    if(err!=ESP_OK)ESP_LOGW(TAG,"BOOT using polling (%s)",esp_err_to_name(err));
    return ESP_OK;
}

bool board_touch(int *x, int *y)
{
    uint8_t t[5];
    if (!touch || !x || !y || reg_read(touch, 0x02, t, sizeof(t)) != ESP_OK) return false;
    const unsigned count = t[0] & 15;
    if (!count || count > 2 || (t[1] & 0x40)) return false; // ignore lift and reserved events
    int px = ((t[1] & 15) << 8) | t[2];
    int py = ((t[3] & 15) << 8) | t[4];
    if (px >= PORTRAIT_W || py >= PORTRAIT_H) return false;
    // Portrait is already calibrated by the panel's native MX bit.
    *x = landscape ? py : px;
    *y = landscape ? PORTRAIT_W - 1 - px : py;
    return true;
}

esp_err_t board_rotate(bool horizontal)
{
    if (!lcd) return ESP_ERR_INVALID_STATE;
    const uint8_t madctl = horizontal ? 0x28 : 0x48; // BGR | (MV or MX)
    xSemaphoreTake(spi_lock, portMAX_DELAY);
    esp_err_t err = esp_lcd_panel_io_tx_param(lcd, 0x36, &madctl, 1);
    if (err == ESP_OK) landscape = horizontal;
    xSemaphoreGive(spi_lock);
    return err;
}

static esp_err_t lcd_init(void)
{
    // Vendor ST7796 power, inversion and gamma settings for this particular glass.
    static const struct {
        uint8_t cmd, count, wait_ms, data[14];
    } seq[] = {
        {0x01,0,20,{0}}, {0x11,0,100,{0}}, {0x36,1,0,{0x48}}, {0x3A,1,0,{0x55}},
        {0x11,0,120,{0}}, {0x3A,1,0,{0x05}},
        {0xF0,1,0,{0xC3}}, {0xF0,1,0,{0x96}}, {0xB4,1,0,{0x01}}, {0xB7,1,0,{0xC6}},
        {0xC0,2,0,{0x80,0x45}}, {0xC1,1,0,{0x13}}, {0xC2,1,0,{0xA7}}, {0xC5,1,0,{0x0A}},
        {0xE8,8,0,{0x40,0x8A,0x00,0x00,0x29,0x19,0xA5,0x33}},
        {0xE0,14,0,{0xD0,0x08,0x0F,0x06,0x06,0x33,0x30,0x33,0x47,0x17,0x13,0x13,0x2B,0x31}},
        {0xE1,14,0,{0xD0,0x0A,0x11,0x0B,0x09,0x07,0x2F,0x33,0x47,0x38,0x15,0x16,0x2C,0x32}},
        {0xF0,1,0,{0x3C}}, {0xF0,1,120,{0x69}}, {0x21,0,0,{0}}, {0x29,0,0,{0}},
    };
    for (size_t i = 0; i < sizeof(seq)/sizeof(seq[0]); i++) {
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(lcd, seq[i].cmd, seq[i].data, seq[i].count),
                            TAG, "ST7796 command 0x%02x", seq[i].cmd);
        if (seq[i].wait_ms) vTaskDelay(pdMS_TO_TICKS(seq[i].wait_ms));
    }
    return board_rotate(true);
}

static esp_err_t send_strip(int x, int y, int w, int rows, uint16_t *pixels)
{
    int x2 = x + w - 1, y2 = y + rows - 1;
    const uint8_t col[] = {x >> 8, x, x2 >> 8, x2};
    const uint8_t row[] = {y >> 8, y, y2 >> 8, y2};
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(lcd, 0x2A, col, 4), TAG, "CASET");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(lcd, 0x2B, row, 4), TAG, "RASET");
    return esp_lcd_panel_io_tx_color(lcd, 0x2C, pixels, w * rows * sizeof(*pixels));
}

esp_err_t board_flush_wait(void)
{
    if (!in_flight) return ESP_OK;
    // SPI2 stays exclusively with the display until the last DMA transaction completes.
    esp_err_t err = esp_lcd_panel_io_tx_param(lcd, -1, NULL, 0);
    in_flight = false;
    xSemaphoreGive(spi_lock);
    return err;
}

esp_err_t board_flush(int x, int y, int w, int h, uint16_t *pixels)
{
    if (!lcd || in_flight) return ESP_ERR_INVALID_STATE;
    const int width = landscape ? PORTRAIT_H : PORTRAIT_W;
    const int height = landscape ? PORTRAIT_W : PORTRAIT_H;
    if (!pixels || !esp_ptr_dma_capable(pixels) || x < 0 || y < 0 || w <= 0 || h <= 0 ||
        w > width - x || h > height - y || w*h > SPI_MAX_BYTES/2) return ESP_ERR_INVALID_ARG;
    lv_draw_rgb565_swap(pixels,(uint32_t)(w*h));
    xSemaphoreTake(spi_lock, portMAX_DELAY);
    in_flight = true;
    esp_err_t err = send_strip(x, y, w, h, pixels);
    if (err != ESP_OK) board_flush_wait();
    return err;
}

static esp_err_t sd_transaction(int slot, sdmmc_command_t *command)
{
    xSemaphoreTake(spi_lock, portMAX_DELAY);
    esp_err_t err = sdspi_host_do_transaction(slot, command);
    xSemaphoreGive(spi_lock);
    return err;
}

static sdmmc_card_t *card;
static bool ready;
void board_sd_guard(bool stop) { __atomic_store_n(&ready,!stop && card!=NULL,__ATOMIC_RELEASE); }
bool board_sd_ready(void) { return __atomic_load_n(&ready,__ATOMIC_ACQUIRE); }
i2c_master_bus_handle_t board_i2c(void) { return i2c; }
esp_err_t board_amp(bool on) { return exio ? reg_write(exio,EXIO_OUT,on ? 0x23 : 3) : ESP_ERR_INVALID_STATE; }
esp_err_t board_unmount_sd(void)
{
    if (!card) return ESP_OK;
    __atomic_store_n(&ready,false,__ATOMIC_RELEASE);
    esp_err_t err=esp_vfs_fat_sdcard_unmount("/sdcard",card);
    // IDF frees card before unregistering the VFS path, including on late errors.
    card=NULL;
    return err;
}

esp_err_t board_mount_sd(void)
{
    if (!lcd || !spi_lock) return ESP_ERR_INVALID_STATE;
    if (card) return ESP_OK;
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = HOST;
    host.do_transaction = sd_transaction;
    sdspi_device_config_t device = SDSPI_DEVICE_CONFIG_DEFAULT();
    device.host_id = HOST;
    device.gpio_cs = TF_CS;
    const esp_vfs_fat_sdmmc_mount_config_t cfg = {.format_if_mount_failed = false, .max_files = 8};
    esp_err_t err = esp_vfs_fat_sdspi_mount("/sdcard", &host, &device, &cfg, &card);
    if (err == ESP_OK) {
        __atomic_store_n(&ready,true,__ATOMIC_RELEASE);
        ESP_LOGI(TAG, "TF mounted %llu bytes at %d kHz",
                 (unsigned long long)card->csd.capacity * card->csd.sector_size, card->real_freq_khz);
    } else {
        card = NULL;
        ESP_LOGW(TAG, "No TF volume (%s); formatting disabled", esp_err_to_name(err));
    }
    return err;
}

esp_err_t board_init(void)
{
    if (i2c) return ESP_ERR_INVALID_STATE;
    const i2c_master_bus_config_t bus = {
        .i2c_port = I2C_NUM_0, .sda_io_num = 27, .scl_io_num = 26,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus, &i2c), TAG, "I2C");
    ESP_RETURN_ON_ERROR(add_device(0x24, &exio), TAG, "CH32 expander");
    ESP_RETURN_ON_ERROR(reg_write(exio, EXIO_PWM, 0), TAG, "Backlight off");
    // EXIO0/1 reset the touch and panel. Keep the EXIO5 audio amplifier off.
    ESP_RETURN_ON_ERROR(reg_write(exio, EXIO_DIR, 0x23), TAG, "EXIO direction");
    for (int i = 0; i < 3; i++) {
        ESP_RETURN_ON_ERROR(reg_write(exio, EXIO_OUT, i == 1 ? 0 : 3), TAG, "Panel reset");
        vTaskDelay(pdMS_TO_TICKS(i == 2 ? 100 : 50));
    }
    if (power_init() != ESP_OK) {
        pmu = NULL;
        ESP_LOGW(TAG, "PMU unavailable, keeping existing rail configuration");
    }
    add_device(0x51, &rtc);
    if (add_device(0x38, &touch) == ESP_OK) {
        esp_err_t err = reg_write(touch, 0xD0, 0); // normal touch, no factory double-tap mode
        ESP_LOGI(TAG, "FT6336 normal reporting: %s", esp_err_to_name(err));
    }
    spi_lock = xSemaphoreCreateMutex();
    if (!spi_lock) return ESP_ERR_NO_MEM;
    ESP_RETURN_ON_ERROR(gpio_set_level(TF_CS, 1), TAG, "TF CS");
    ESP_RETURN_ON_ERROR(gpio_set_direction(TF_CS, GPIO_MODE_OUTPUT), TAG, "TF CS output");
    ESP_RETURN_ON_ERROR(gpio_set_level(LCD_CS, 1), TAG, "LCD CS");
    ESP_RETURN_ON_ERROR(gpio_set_direction(LCD_CS, GPIO_MODE_OUTPUT), TAG, "LCD CS output");
    const spi_bus_config_t spi = {
        .sclk_io_num = 6, .mosi_io_num = 7, .miso_io_num = 2, .quadwp_io_num = -1,
        .quadhd_io_num = -1, .max_transfer_sz = SPI_MAX_BYTES,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(HOST, &spi, SPI_DMA_CH_AUTO), TAG, "SPI2");
    const esp_lcd_panel_io_spi_config_t io = {
        .cs_gpio_num = LCD_CS, .dc_gpio_num = 5, .pclk_hz = 60000000,
        .trans_queue_depth = 1, .lcd_cmd_bits = 8, .lcd_param_bits = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi(HOST, &io, &lcd), TAG, "LCD transport");
    ESP_RETURN_ON_ERROR(lcd_init(), TAG, "LCD init");
    ESP_LOGI(TAG, "ST7796 landscape 480x320 RGB565, FT6336=%d RTC=%d PMU=%d",
             !!touch, !!rtc, !!pmu);
    return ESP_OK;
}

static uint8_t bcd(int v) { return ((v / 10) << 4) | (v % 10); }

// PCF85063A registers 04h..0Ah must be updated in one burst.
static bool write_clock(const struct tm *t)
{
    static const int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    struct tm check;
    uint8_t ctrl;
    if(!rtc || !t || t->tm_year<100 || t->tm_year>199 ||
        t->tm_mon<0 || t->tm_mon>11 || t->tm_mday<1 ||
        t->tm_mday>days[t->tm_mon]+(t->tm_mon==1 && t->tm_year%4==0) ||
        t->tm_wday<0 || t->tm_wday>6 || t->tm_hour<0 || t->tm_hour>23 ||
        t->tm_min<0 || t->tm_min>59 || t->tm_sec<0 || t->tm_sec>59) return false;
    if(reg_read(rtc,0,&ctrl,1)!=ESP_OK) return false;
    if((ctrl&0x22) && reg_write(rtc,0,ctrl&~0x22)!=ESP_OK) return false;
    const uint8_t cfg[]={0x04,bcd(t->tm_sec),bcd(t->tm_min),bcd(t->tm_hour),
                         bcd(t->tm_mday),bcd(t->tm_wday),bcd(t->tm_mon+1),bcd(t->tm_year-100)};
    return i2c_master_transmit(rtc,cfg,sizeof cfg,50)==ESP_OK && board_rtc_read(&check)
        && t->tm_year==check.tm_year && t->tm_mon==check.tm_mon && t->tm_mday==check.tm_mday
        && t->tm_hour==check.tm_hour && t->tm_min==check.tm_min;
}
esp_err_t board_rtc_set(const struct tm *t) { return write_clock(t)?ESP_OK:ESP_FAIL; }
#ifdef QG_ACCEPTANCE
bool board_rtc_set_if_invalid(const struct tm *t) {
    struct tm check;
    return !board_rtc_read(&check) && write_clock(t);
}
#endif
