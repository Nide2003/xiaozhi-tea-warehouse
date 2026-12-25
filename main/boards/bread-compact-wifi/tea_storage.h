#ifndef __TEA_STORAGE_H__
#define __TEA_STORAGE_H__

#include "mcp_server.h"

#include <driver/gpio.h>
#include <esp_adc/adc_oneshot.h>

#include <mutex>

class TeaStorage {
public:
    TeaStorage(gpio_num_t dht_gpio,
               gpio_num_t ldr_gpio,
               gpio_num_t buzzer_gpio);

private:
    gpio_num_t dht_gpio_;
    gpio_num_t ldr_gpio_;
    gpio_num_t buzzer_gpio_;

    adc_oneshot_unit_handle_t adc_handle_ = nullptr;
    adc_channel_t ldr_channel_ = ADC_CHANNEL_0;

    bool dht_valid_ = false;
    float dht_temp_ = 0.0f;
    float dht_humi_ = 0.0f;
    int64_t dht_last_us_ = 0;

    bool light_reverse_ = false;
    int light_dark_raw_ = 120;
    int light_bright_raw_ = 2600;
    int64_t dashboard_until_us_ = 0;

    int64_t sun_timer_end_us_ = 0;
    int64_t last_alarm_us_ = 0;
    int64_t last_check_us_ = 0;
    std::mutex dht_mutex_;

    void InitDht();
    void InitLdr();
    void InitBuzzer();

    bool ReadDhtRaw(uint8_t *data);
    bool ReadDht(float &temperature, float &humidity);
    int ReadLightRaw();
    int LightPercent();
    void LoadLightCal();
    void SaveLightCal();
    void Beep(int times);

    static void DashboardTaskEntry(void *arg);
    void DashboardLoop();

    static void MonitorTaskEntry(void *arg);
    void MonitorLoop();

    void RegisterTools();
};

#endif
