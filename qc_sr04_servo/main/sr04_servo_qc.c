#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"

#define PIN_TRIG        GPIO_NUM_2
#define PIN_ECHO        GPIO_NUM_8
#define PIN_SERVO       GPIO_NUM_38
#define TIMEOUT_US      30000

static int sr04_ok  = 0;
static int sr04_try = 0;

static int level_probe(gpio_num_t pin, bool pullup)
{
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << pin,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = pullup ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = pullup ? GPIO_PULLDOWN_DISABLE : GPIO_PULLDOWN_ENABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
    esp_rom_delay_us(3000);
    return gpio_get_level(pin);
}

static void echo_line_check(void)
{
    int hi = level_probe(PIN_ECHO, true);
    int lo = level_probe(PIN_ECHO, false);
    printf("  ECHO (GPIO%d) 上拉读=%d 下拉读=%d\n", (int)PIN_ECHO, hi, lo);
    if (hi == 1 && lo == 0) {
        printf("  => 这根线是悬空的：Echo 线没插进板子，或者模块根本没上电\n");
    } else if (hi == 0 && lo == 0) {
        printf("  => 线上有负载在拉低，说明线插上了（接了 2k 分压电阻时也会是这个结果）\n");
    } else {
        printf("  => 一直被拉高：Echo 可能短到 VCC/5V，或者 Trig 和 Echo 插反了\n");
    }
}

static int echo_once(gpio_num_t trig, gpio_num_t echo, int *out_us)
{
    gpio_set_level(trig, 0);
    esp_rom_delay_us(5);
    gpio_set_level(trig, 1);
    esp_rom_delay_us(10);
    gpio_set_level(trig, 0);

    int64_t t0 = esp_timer_get_time();
    while (gpio_get_level(echo) == 0) {
        if (esp_timer_get_time() - t0 > TIMEOUT_US) return -1;
    }
    int64_t t1 = esp_timer_get_time();
    while (gpio_get_level(echo) == 1) {
        if (esp_timer_get_time() - t1 > TIMEOUT_US) return -2;
    }
    int64_t t2 = esp_timer_get_time();
    *out_us = (int)(t2 - t1);
    return 0;
}

static void sr04_batch(gpio_num_t trig, gpio_num_t echo, int n, const char *tag, bool count)
{
    gpio_config_t o = { .pin_bit_mask = 1ULL << trig, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&o);
    gpio_config_t i = { .pin_bit_mask = 1ULL << echo,
                        .mode = GPIO_MODE_INPUT,
                        .pull_down_en = GPIO_PULLDOWN_ENABLE };
    gpio_config(&i);
    gpio_set_level(trig, 0);
    vTaskDelay(pdMS_TO_TICKS(50));

    int ok = 0, us = 0;
    printf("  %s : TRIG=GPIO%d ECHO=GPIO%d，连测 %d 次\n", tag, (int)trig, (int)echo, n);
    for (int k = 0; k < n; k++) {
        int rc = echo_once(trig, echo, &us);
        if (rc == 0) {
            ok++;
            printf("    #%-2d 回波 %4dus  =  %dcm\n", k + 1, us, us / 58);
        } else if (rc == -1) {
            printf("    #%-2d 无上升沿：30ms 内 Echo 一直低\n", k + 1);
        } else {
            printf("    #%-2d 高电平不落：Echo 一直高\n", k + 1);
        }
        vTaskDelay(pdMS_TO_TICKS(60));
    }
    printf("    => %s 成功 %d/%d\n", tag, ok, n);
    if (count) {
        sr04_ok  += ok;
        sr04_try += n;
    }
}

static void hunt_echo(void)
{
    const int pins[] = {1, 9, 10, 11, 12, 14, 21};
    printf("  Echo 换脚搜寻：TRIG 固定 GPIO2，Echo 依次换到别的脚\n");
    for (int i = 0; i < 7; i++) {
        gpio_config_t o = { .pin_bit_mask = 1ULL << PIN_TRIG, .mode = GPIO_MODE_OUTPUT };
        gpio_config(&o);
        gpio_config_t in = { .pin_bit_mask = 1ULL << pins[i],
                             .mode = GPIO_MODE_INPUT,
                             .pull_down_en = GPIO_PULLDOWN_ENABLE };
        gpio_config(&in);
        gpio_set_level(PIN_TRIG, 0);
        vTaskDelay(pdMS_TO_TICKS(40));

        int ok = 0, us = 0;
        for (int k = 0; k < 2; k++) {
            if (echo_once(PIN_TRIG, (gpio_num_t)pins[i], &us) == 0) {
                ok++;
                printf("    GPIO%-2d 有回波 %4dus = %dcm  <<<\n", pins[i], us, us / 58);
            }
            vTaskDelay(pdMS_TO_TICKS(60));
        }
        if (!ok) printf("    GPIO%-2d 无\n", pins[i]);
    }
}

static void hunt_trig(void)
{
    const int pins[] = {1, 9, 10, 11, 12, 14, 21};
    printf("  Trig 换脚搜寻：ECHO 固定 GPIO8，Trig 依次换到别的脚\n");
    gpio_config_t in = { .pin_bit_mask = 1ULL << PIN_ECHO,
                         .mode = GPIO_MODE_INPUT,
                         .pull_down_en = GPIO_PULLDOWN_ENABLE };
    gpio_config(&in);
    for (int i = 0; i < 7; i++) {
        gpio_config_t o = { .pin_bit_mask = 1ULL << pins[i], .mode = GPIO_MODE_OUTPUT };
        gpio_config(&o);
        gpio_set_level((gpio_num_t)pins[i], 0);
        vTaskDelay(pdMS_TO_TICKS(40));

        int ok = 0, us = 0;
        for (int k = 0; k < 2; k++) {
            if (echo_once((gpio_num_t)pins[i], PIN_ECHO, &us) == 0) {
                ok++;
                printf("    GPIO%-2d 有回波 %4dus = %dcm  <<<\n", pins[i], us, us / 58);
            }
            vTaskDelay(pdMS_TO_TICKS(60));
        }
        if (!ok) printf("    GPIO%-2d 无\n", pins[i]);
    }
}

static void servo_bind(gpio_num_t pin)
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
        .gpio_num   = pin,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = LEDC_CHANNEL_0,
        .timer_sel  = LEDC_TIMER_0,
        .duty       = 0,
        .hpoint     = 0,
        .intr_type  = LEDC_INTR_DISABLE,
    };
    ledc_channel_config(&c);
    vTaskDelay(pdMS_TO_TICKS(30));
}

static void servo_pulse(int us)
{
    if (us < 400)  us = 400;
    if (us > 2600) us = 2600;
    uint32_t duty = (uint32_t)((int64_t)us * 16384 / 20000);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static void servo_deg(int deg)
{
    servo_pulse(500 + deg * 2000 / 180);
}

static void servo_sweep(void)
{
    printf("  正向扫描 0 -> 180，每步 10 度，每步 0.25 秒，盯住舵机臂\n");
    for (int d = 0; d <= 180; d += 10) {
        int pulse = 500 + d * 2000 / 180;
        servo_deg(d);
        printf("    %3d deg  %4dus\n", d, pulse);
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    printf("  反向 180 -> 0\n");
    for (int d = 180; d >= 0; d -= 10) {
        servo_deg(d);
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    printf("  抖动测试 45 <-> 135，来回 6 次\n");
    for (int k = 0; k < 6; k++) {
        servo_deg(45);
        vTaskDelay(pdMS_TO_TICKS(200));
        servo_deg(135);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    servo_deg(90);
}

static void servo_hunt(void)
{
    const int pins[] = {38, 14, 9, 10, 11, 12};
    printf("  信号线换脚搜寻：同一串动作依次在 6 个脚上输出\n");
    for (int i = 0; i < 6; i++) {
        printf("    -> 现在输出到 GPIO%d，看 3 秒\n", pins[i]);
        servo_bind((gpio_num_t)pins[i]);
        for (int k = 0; k < 3; k++) {
            servo_deg(45);
            vTaskDelay(pdMS_TO_TICKS(350));
            servo_deg(135);
            vTaskDelay(pdMS_TO_TICKS(350));
        }
        servo_deg(90);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

void app_main(void)
{
    printf("\n============================================================\n");
    printf("        HC-SR04 + SG90 专项详细检查\n");
    printf("------------------------------------------------------------\n");
    printf("  TRIG  GPIO2      ECHO  GPIO8      SERVO GPIO38\n");
    printf("  全程约 70 秒，第 5 步开始请盯住舵机臂\n");
    printf("============================================================\n");

    printf("\n[1/6] Echo 线路悬空检查（判断线有没有真正接到模块）\n");
    echo_line_check();

    printf("\n[2/6] HC-SR04 按当前接法测 10 次\n");
    sr04_batch(PIN_TRIG, PIN_ECHO, 10, "标准接法", true);

    printf("\n[3/6] 把 Trig 和 Echo 反过来测 5 次（验证是不是插反了）\n");
    sr04_batch(PIN_ECHO, PIN_TRIG, 5, "对调接法", false);

    printf("\n[4/6] 换脚搜寻：先找 Echo 在哪，再找 Trig 在哪\n");
    hunt_echo();
    hunt_trig();

    printf("\n[5/6] 舵机全程扫描（现在开始动，注意看）\n");
    servo_bind(PIN_SERVO);
    servo_sweep();

    printf("\n[6/6] 舵机信号线换脚搜寻\n");
    servo_hunt();

    printf("\n========================= 结论 =========================\n");
    printf(" 超声波标准接法成功 %d/%d\n", sr04_ok, sr04_try);
    if (sr04_ok > 0) {
        printf("   -> 有回波，链路是通的\n");
    } else {
        printf("   -> 一次都没有回波。按顺序查：\n");
        printf("      1) 模块 VCC 是不是插在 5V（不是 3V3）\n");
        printf("      2) 模块 GND 和板子 GND 是不是同一根线\n");
        printf("      3) Echo 上的 1k 串、2k 下地有没有接反\n");
        printf("      4) 用 [1] 的结果判断：显示悬空就是线没插到底或者模块没电\n");
    }
    printf(" 舵机：\n");
    printf("   第 5 步动了          -> 供电和信号都正常\n");
    printf("   第 5 步不动，第 6 步某个脚动了 -> 信号线插错脚了，按上面提示的脚号改\n");
    printf("   第 5、6 步都不动      -> 5V/GND 没到舵机，量红棕两线应为 4.7~5.1V\n");
    printf("========================================================\n");

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
