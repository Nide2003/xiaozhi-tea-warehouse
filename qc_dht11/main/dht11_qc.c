#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "esp_chip_info.h"
#include "esp_idf_version.h"

#define PIN_DHT      GPIO_NUM_21
#define PIN_TRIG     GPIO_NUM_2
#define PIN_ECHO     GPIO_NUM_8
#define PIN_SERVO    GPIO_NUM_38
#define PIN_BUZZ     GPIO_NUM_13
#define LDR_ADC_CH   ADC_CHANNEL_0
#define LDR_GPIO     GPIO_NUM_1

#define BIT_THRESHOLD_US 45
#define SR04_TIMEOUT_US  30000

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

typedef struct {
    int     resp_low_us;
    int     resp_high_us;
    int     bit_high_us[40];
    int     bit_count;
    uint8_t data[5];
    bool    checksum_ok;
    int     err;
} dht11_frame_t;

static int wait_level(gpio_num_t pin, int level, int timeout_us)
{
    int64_t t0 = esp_timer_get_time();
    while (gpio_get_level(pin) != level) {
        if ((int32_t)(esp_timer_get_time() - t0) > timeout_us) return -1;
    }
    return (int32_t)(esp_timer_get_time() - t0);
}

static void dht11_gpio_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_DHT,
        .mode         = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
    gpio_set_level(PIN_DHT, 1);
}

static int dht11_read(dht11_frame_t *f)
{
    memset(f, 0, sizeof(*f));
    int rc = 0;
    int d;

    gpio_set_level(PIN_DHT, 0);
    vTaskDelay(pdMS_TO_TICKS(20));

    portENTER_CRITICAL(&s_mux);
    gpio_set_level(PIN_DHT, 1);

    if (wait_level(PIN_DHT, 0, 120) < 0) { rc = -1; goto out; }
    d = wait_level(PIN_DHT, 1, 150); if (d < 0) { rc = -2; goto out; }
    f->resp_low_us = d;
    d = wait_level(PIN_DHT, 0, 150); if (d < 0) { rc = -2; goto out; }
    f->resp_high_us = d;

    for (int i = 0; i < 40; i++) {
        if (wait_level(PIN_DHT, 1, 120) < 0) { rc = -3; f->bit_count = i; goto out; }
        d = wait_level(PIN_DHT, 0, 120);
        if (d < 0) { rc = -3; f->bit_count = i; goto out; }
        f->bit_high_us[i] = d;
        f->data[i / 8] = (uint8_t)((f->data[i / 8] << 1) | (d > BIT_THRESHOLD_US ? 1 : 0));
        f->bit_count = i + 1;
    }

out:
    portEXIT_CRITICAL(&s_mux);

    if (rc == 0) {
        uint8_t sum = (uint8_t)(f->data[0] + f->data[1] + f->data[2] + f->data[3]);
        f->checksum_ok = (sum == f->data[4]);
        if (!f->checksum_ok) rc = -4;
    }
    f->err = rc;
    return rc;
}

static bool test_dht11(void)
{
    printf("\n[1/5] DHT11 (GPIO%d)\n", (int)PIN_DHT);
    dht11_gpio_init();
    int pass = 0;
    for (int i = 0; i < 3; i++) {
        dht11_frame_t f;
        int rc = dht11_read(&f);
        if (rc == 0) {
            pass++;
            printf("  #%d  %d.%d %%RH  %d.%d C   resp %d/%dus  checksum OK\n",
                   i + 1, f.data[0], f.data[1], f.data[2], f.data[3],
                   f.resp_low_us, f.resp_high_us);
        } else {
            printf("  #%d  FAIL err=%d\n", i + 1, rc);
        }
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
    bool ok = (pass >= 2);
    printf("  => %s (%d/3)\n", ok ? "PASS" : "FAIL", pass);
    return ok;
}

static bool test_ldr(void)
{
    printf("\n[2/5] LDR (ADC1_CH0 / GPIO%d)\n", (int)LDR_GPIO);
    adc_oneshot_unit_handle_t adc1;
    adc_oneshot_unit_init_cfg_t init_cfg = { .unit_id = ADC_UNIT_1 };
    if (adc_oneshot_new_unit(&init_cfg, &adc1) != ESP_OK) return false;

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten    = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    adc_oneshot_config_channel(adc1, LDR_ADC_CH, &chan_cfg);

    int min = 4095, max = 0, raw = 0;
    for (int i = 0; i < 6; i++) {
        adc_oneshot_read(adc1, LDR_ADC_CH, &raw);
        if (raw < min) min = raw;
        if (raw > max) max = raw;
        printf("  raw=%4d  %.2fV\n", raw, raw * 3.3f / 4095.0f);
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    if (max == 0) {
        printf("  读到 0，切换到内部上拉模式再测 6 次（光敏电阻一脚接 GPIO1 一脚接 GND 时用这个）\n");
        gpio_set_pull_mode(LDR_GPIO, GPIO_PULLUP_ONLY);
        min = 4095; max = 0;
        for (int i = 0; i < 6; i++) {
            adc_oneshot_read(adc1, LDR_ADC_CH, &raw);
            if (raw < min) min = raw;
            if (raw > max) max = raw;
            printf("  raw=%4d  %.2fV\n", raw, raw * 3.3f / 4095.0f);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        adc_oneshot_del_unit(adc1);
        bool ok2 = (max < 4095) && (max > min);
        printf("  range %d..%d\n", min, max);
        printf("  => %s\n", ok2 ? "PASS (内部上拉模式，遮住光敏电阻数值应该会变)" : "FAIL (内部上拉也没反应，检查线有没有插到底)");
        return ok2;
    }

    adc_oneshot_del_unit(adc1);
    bool ok = (max < 4095) && (min > 0);
    printf("  range %d..%d\n", min, max);
    printf("  => %s\n", ok ? "PASS (遮住光敏电阻数值应该会变)" : "FAIL (卡在 4095，检查分压接法)");
    return ok;
}

static int sr04_once(void)
{
    gpio_set_level(PIN_TRIG, 0);
    esp_rom_delay_us(2);
    gpio_set_level(PIN_TRIG, 1);
    esp_rom_delay_us(10);
    gpio_set_level(PIN_TRIG, 0);

    int64_t t0 = esp_timer_get_time();
    while (gpio_get_level(PIN_ECHO) == 0) {
        if (esp_timer_get_time() - t0 > SR04_TIMEOUT_US) return -1;
    }
    int64_t t1 = esp_timer_get_time();
    while (gpio_get_level(PIN_ECHO) == 1) {
        if (esp_timer_get_time() - t1 > SR04_TIMEOUT_US) return -1;
    }
    int64_t t2 = esp_timer_get_time();
    return (int)((t2 - t1) / 58);
}

static int sr04_median(void)
{
    int v[5];
    int n = 0;
    for (int i = 0; i < 5; i++) {
        int d = sr04_once();
        if (d > 0) v[n++] = d;
        vTaskDelay(pdMS_TO_TICKS(70));
    }
    if (n == 0) return -1;
    for (int i = 1; i < n; i++) {
        int k = v[i], j = i - 1;
        while (j >= 0 && v[j] > k) { v[j + 1] = v[j]; j--; }
        v[j + 1] = k;
    }
    return v[n / 2];
}

static bool test_sr04(void)
{
    printf("\n[3/5] HC-SR04 (TRIG GPIO%d / ECHO GPIO%d)\n", (int)PIN_TRIG, (int)PIN_ECHO);
    gpio_config_t out = {
        .pin_bit_mask = 1ULL << PIN_TRIG,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&out);
    gpio_config_t in = {
        .pin_bit_mask = 1ULL << PIN_ECHO,
        .mode = GPIO_MODE_INPUT,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
    };
    gpio_config(&in);
    gpio_set_level(PIN_TRIG, 0);

    int d = sr04_median();
    if (d < 0) { printf("  => FAIL (no echo, 检查 Trig 线 / 模块供电)\n"); return false; }
    printf("  distance ~ %d cm\n", d);
    bool ok = (d >= 2 && d <= 400);
    printf("  => %s\n", ok ? "PASS" : "FAIL (out of 2-400cm range)");
    return ok;
}

static void servo_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_14_BIT,
        .timer_num       = LEDC_TIMER_0,
        .freq_hz         = 50,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&t);
    ledc_channel_config_t c = {
        .gpio_num   = PIN_SERVO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = LEDC_CHANNEL_0,
        .timer_sel  = LEDC_TIMER_0,
        .duty       = 0,
        .hpoint     = 0,
    };
    ledc_channel_config(&c);
}

static void servo_angle(int deg)
{
    int pulse = 500 + deg * 2000 / 180;
    uint32_t duty = (uint32_t)((int64_t)pulse * 16384 / 20000);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static bool test_servo(void)
{
    printf("\n[4/5] SG90 servo (GPIO%d)\n", (int)PIN_SERVO);
    servo_init();
    int seq[4] = {0, 90, 180, 90};
    for (int i = 0; i < 4; i++) {
        printf("  -> %d deg\n", seq[i]);
        servo_angle(seq[i]);
        vTaskDelay(pdMS_TO_TICKS(800));
    }
    servo_angle(90);
    printf("  => done, watch the arm (manual check)\n");
    return true;
}

static bool test_buzzer(void)
{
    printf("\n[5/5] Buzzer (GPIO%d)\n", (int)PIN_BUZZ);
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << PIN_BUZZ,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&cfg);
    for (int i = 0; i < 3; i++) {
        gpio_set_level(PIN_BUZZ, 1);
        vTaskDelay(pdMS_TO_TICKS(200));
        gpio_set_level(PIN_BUZZ, 0);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    printf("  => done, listen for 3 beeps (manual check)\n");
    return true;
}

void app_main(void)
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);

    printf("\n==================================================\n");
    printf("      ESP32-S3 外设联调质检 (ESP-IDF %s)\n", esp_get_idf_version());
    printf("--------------------------------------------------\n");
    printf(" DHT11 GPIO21 | LDR GPIO1 | SR04 2/8 | Servo 38 | Buzz 13\n");
    printf("==================================================\n");

    bool r1 = test_dht11();
    bool r2 = test_ldr();
    bool r3 = test_sr04();
    bool r4 = test_servo();
    bool r5 = test_buzzer();

    printf("\n=================== 总览 ===================\n");
    printf(" DHT11      : %s\n", r1 ? "PASS" : "FAIL");
    printf(" LDR        : %s\n", r2 ? "PASS" : "FAIL");
    printf(" HC-SR04    : %s\n", r3 ? "PASS" : "FAIL");
    printf(" SG90       : %s (manual)\n", r4 ? "DONE" : "SKIP");
    printf(" Buzzer     : %s (manual)\n", r5 ? "DONE" : "SKIP");
    printf("============================================\n");

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
