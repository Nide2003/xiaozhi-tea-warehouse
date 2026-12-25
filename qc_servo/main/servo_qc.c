#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/ledc.h"
#include "driver/gpio.h"

#define PIN_SERVO   GPIO_NUM_38
#define PIN_LED     GPIO_NUM_48
#define SERVO_TIMER LEDC_TIMER_0
#define SERVO_CHAN  LEDC_CHANNEL_0
#define SERVO_MODE  LEDC_LOW_SPEED_MODE
#define SERVO_BITS  LEDC_TIMER_14_BIT
#define SERVO_HZ    50
#define PERIOD_US   20000

static void servo_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode      = SERVO_MODE,
        .duty_resolution = SERVO_BITS,
        .timer_num       = SERVO_TIMER,
        .freq_hz         = SERVO_HZ,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&t);

    ledc_channel_config_t c = {
        .gpio_num   = PIN_SERVO,
        .speed_mode = SERVO_MODE,
        .channel    = SERVO_CHAN,
        .timer_sel  = SERVO_TIMER,
        .duty       = 0,
        .hpoint     = 0,
        .intr_type  = LEDC_INTR_DISABLE,
    };
    ledc_channel_config(&c);
}

static void servo_us(int us)
{
    uint32_t duty = (uint32_t)((int64_t)us * 16384 / PERIOD_US);
    ledc_set_duty(SERVO_MODE, SERVO_CHAN, duty);
    ledc_update_duty(SERVO_MODE, SERVO_CHAN);
    printf("  -> 脉宽 %4d us   duty %4u   按 180 度舵机算约 %3d 度\n",
           us, (unsigned)duty, (us - 500) * 180 / 2000);
}

void app_main(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_LED,
        .mode         = GPIO_MODE_OUTPUT,
    };
    gpio_config(&io);
    gpio_set_level(PIN_LED, 0);

    printf("\n============================================================\n");
    printf("  舵机扫频检查   信号 GPIO38   脉宽 1000~2000us 每档 1.2 秒\n");
    printf("  判定方法：180 度舵机 -> 摆臂缓慢扫过去再扫回来\n");
    printf("            360 度舵机 -> 一个方向由慢到快，过 1500 后反方向\n");
    printf("  板载 LED 每换一档闪一次，闪就说明程序在跑\n");
    printf("============================================================\n");

    servo_init();

    printf("\n[基准] 先给 1500us 两秒，此时舵机应当静止（180 度在中位，360 度在停止点）\n");
    servo_us(1500);
    vTaskDelay(pdMS_TO_TICKS(2000));

    int round = 0;
    while (1) {
        round++;
        printf("\n========== 第 %d 轮：由小往大扫 ==========\n", round);
        for (int us = 1000; us <= 2000; us += 100) {
            gpio_set_level(PIN_LED, 1);
            servo_us(us);
            vTaskDelay(pdMS_TO_TICKS(1200));
            gpio_set_level(PIN_LED, 0);
        }
        printf("\n========== 第 %d 轮：由大往小扫 ==========\n", round);
        for (int us = 2000; us >= 1000; us -= 100) {
            gpio_set_level(PIN_LED, 1);
            servo_us(us);
            vTaskDelay(pdMS_TO_TICKS(1200));
            gpio_set_level(PIN_LED, 0);
        }
    }
}
