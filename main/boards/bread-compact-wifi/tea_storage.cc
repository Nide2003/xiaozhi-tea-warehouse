#include "tea_storage.h"

#include <cstring>
#include <cstdio>
#include <cmath>
#include <string>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <driver/gpio.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <esp_log.h>
#include <nvs.h>

#include "board.h"
#include "display.h"

static const char *TAG = "TeaStorage";

static void WifiTuneTask(void *arg);

static portMUX_TYPE s_dht_mux = portMUX_INITIALIZER_UNLOCKED;

static const int kDhtBitThresholdUs = 45;

static const int kSunDryGoodPct = 70;
static const int kSunDryWeakPct = 40;
static const int64_t kDashboardHoldUs = 15 * 1000 * 1000;

static const char *kNvsNamespace = "tea";
static const char *kNvsDark = "l_dark";
static const char *kNvsBright = "l_bright";
static const int kDefaultDarkRaw = 120;
static const int kDefaultBrightRaw = 2600;
static const int kMinLightSpan = 200;

static void TempToText(float t, char *buf, size_t size)
{
    // 统一输出阿拉伯数字，例如 "26.2度"。
    // 中文数字（二、十、摄、氏等）在 OLED 内置字体里没有字形，写出来会变成空白。
    snprintf(buf, size, "%.1f度", t);
}

static int WaitLevel(gpio_num_t pin, int level, int timeout_us)
{
    int64_t start = esp_timer_get_time();
    while (gpio_get_level(pin) != level) {
        if ((int32_t)(esp_timer_get_time() - start) > timeout_us) {
            return -1;
        }
    }
    return (int32_t)(esp_timer_get_time() - start);
}

TeaStorage::TeaStorage(gpio_num_t dht_gpio,
                       gpio_num_t ldr_gpio,
                       gpio_num_t buzzer_gpio)
    : dht_gpio_(dht_gpio),
      ldr_gpio_(ldr_gpio),
      buzzer_gpio_(buzzer_gpio)
{
    InitDht();
    InitLdr();
    InitBuzzer();

    Beep(2);
    ESP_LOGI(TAG, "buzzer self test on gpio %d", (int)buzzer_gpio_);

    RegisterTools();
    ESP_LOGI(TAG, "tea env monitor ready: dht=%d ldr=%d buzzer=%d",
             (int)dht_gpio_, (int)ldr_gpio_, (int)buzzer_gpio_);

    xTaskCreate(WifiTuneTask, "wifi_tune", 3072, nullptr, 2, nullptr);
    xTaskCreate(DashboardTaskEntry, "tea_ui", 3072, this, 1, nullptr);
    xTaskCreate(MonitorTaskEntry, "tea_mon", 4096, this, 3, nullptr);
}

void TeaStorage::InitDht()
{
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << dht_gpio_;
    io.mode = GPIO_MODE_INPUT_OUTPUT_OD;
    io.pull_up_en = GPIO_PULLUP_ENABLE;
    io.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&io);
    gpio_set_level(dht_gpio_, 1);
}

void TeaStorage::InitLdr()
{
    adc_oneshot_unit_init_cfg_t init_cfg = {};
    init_cfg.unit_id = ADC_UNIT_1;
    if (adc_oneshot_new_unit(&init_cfg, &adc_handle_) != ESP_OK) {
        ESP_LOGE(TAG, "adc unit init failed");
        adc_handle_ = nullptr;
        return;
    }

    adc_oneshot_chan_cfg_t chan_cfg = {};
    chan_cfg.atten = ADC_ATTEN_DB_12;
    chan_cfg.bitwidth = ADC_BITWIDTH_12;
    adc_oneshot_config_channel(adc_handle_, ldr_channel_, &chan_cfg);

    LoadLightCal();
}

void TeaStorage::InitBuzzer()
{
    gpio_config_t cfg = {};
    cfg.pin_bit_mask = 1ULL << buzzer_gpio_;
    cfg.mode = GPIO_MODE_OUTPUT;
    cfg.pull_up_en = GPIO_PULLUP_DISABLE;
    cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
    cfg.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&cfg);
    gpio_set_level(buzzer_gpio_, 0);
}

void TeaStorage::LoadLightCal()
{
    light_dark_raw_ = kDefaultDarkRaw;
    light_bright_raw_ = kDefaultBrightRaw;

    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) == ESP_OK) {
        int32_t dark = 0;
        int32_t bright = 0;
        if (nvs_get_i32(handle, kNvsDark, &dark) == ESP_OK &&
            nvs_get_i32(handle, kNvsBright, &bright) == ESP_OK &&
            bright - dark >= kMinLightSpan) {
            light_dark_raw_ = (int)dark;
            light_bright_raw_ = (int)bright;
        }
        nvs_close(handle);
    }

    ESP_LOGI(TAG, "light cal dark=%d bright=%d", light_dark_raw_, light_bright_raw_);
}

void TeaStorage::SaveLightCal()
{
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return;
    }
    nvs_set_i32(handle, kNvsDark, light_dark_raw_);
    nvs_set_i32(handle, kNvsBright, light_bright_raw_);
    nvs_commit(handle);
    nvs_close(handle);
}

bool TeaStorage::ReadDhtRaw(uint8_t *data)
{
    memset(data, 0, 5);

    gpio_set_level(dht_gpio_, 0);
    vTaskDelay(pdMS_TO_TICKS(20));

    portENTER_CRITICAL(&s_dht_mux);
    gpio_set_level(dht_gpio_, 1);

    bool ok = false;
    do {
        if (WaitLevel(dht_gpio_, 0, 120) < 0) break;
        if (WaitLevel(dht_gpio_, 1, 150) < 0) break;
        if (WaitLevel(dht_gpio_, 0, 150) < 0) break;

        int i = 0;
        for (; i < 40; i++) {
            if (WaitLevel(dht_gpio_, 1, 120) < 0) break;
            int high_us = WaitLevel(dht_gpio_, 0, 120);
            if (high_us < 0) break;
            data[i / 8] = (uint8_t)((data[i / 8] << 1) | (high_us > kDhtBitThresholdUs ? 1 : 0));
        }
        ok = (i == 40);
    } while (false);

    portEXIT_CRITICAL(&s_dht_mux);
    return ok;
}

bool TeaStorage::ReadDht(float &temperature, float &humidity)
{
    std::lock_guard<std::mutex> lock(dht_mutex_);

    int64_t now = esp_timer_get_time();
    if (dht_valid_ && (now - dht_last_us_) < 10000000) {
        temperature = dht_temp_;
        humidity = dht_humi_;
        return true;
    }

    for (int attempt = 0; attempt < 2; attempt++) {
        uint8_t data[5];
        if (ReadDhtRaw(data)) {
            uint8_t sum = (uint8_t)(data[0] + data[1] + data[2] + data[3]);
            if (sum == data[4]) {
                humidity = data[0] + data[1] * 0.1f;
                temperature = data[2] + data[3] * 0.1f;
                dht_temp_ = temperature;
                dht_humi_ = humidity;
                dht_valid_ = true;
                dht_last_us_ = esp_timer_get_time();
                return true;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    return false;
}

int TeaStorage::ReadLightRaw()
{
    if (adc_handle_ == nullptr) {
        return -1;
    }

    int sum = 0;
    int raw = 0;
    for (int i = 0; i < 8; i++) {
        adc_oneshot_read(adc_handle_, ldr_channel_, &raw);
        sum += raw;
    }
    return sum / 8;
}

int TeaStorage::LightPercent()
{
    int raw = ReadLightRaw();
    if (raw < 0) {
        return -1;
    }

    int span = light_bright_raw_ - light_dark_raw_;
    if (span < kMinLightSpan) {
        span = kMinLightSpan;
    }

    int pct = (raw - light_dark_raw_) * 100 / span;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return light_reverse_ ? (100 - pct) : pct;
}

static void WifiTuneTask(void *)
{
    for (int i = 0; i < 40; i++) {
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_err_t e1 = esp_wifi_set_max_tx_power(52);
        esp_err_t e2 = esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
        if (e1 == ESP_OK && e2 == ESP_OK) {
            ESP_LOGI(TAG, "wifi tuned: tx 13dBm, modem sleep on");
            break;
        }
    }
    vTaskDelete(nullptr);
}

void TeaStorage::Beep(int times)
{
    if (times < 1) times = 1;
    if (times > 10) times = 10;
    ESP_LOGI(TAG, "beep %d time(s)", times);
    for (int i = 0; i < times; i++) {
        gpio_set_level(buzzer_gpio_, 1);
        vTaskDelay(pdMS_TO_TICKS(120));
        gpio_set_level(buzzer_gpio_, 0);
        vTaskDelay(pdMS_TO_TICKS(120));
    }
}

void TeaStorage::DashboardTaskEntry(void *arg)
{
    static_cast<TeaStorage *>(arg)->DashboardLoop();
}

void TeaStorage::DashboardLoop()
{
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(500));
        if (dashboard_until_us_ > 0 && esp_timer_get_time() > dashboard_until_us_) {
            dashboard_until_us_ = 0;
            auto display = Board::GetInstance().GetDisplay();
            if (display != nullptr) {
                display->HideDashboard();
            }
        }
    }
}

void TeaStorage::MonitorTaskEntry(void *arg)
{
    static_cast<TeaStorage *>(arg)->MonitorLoop();
}

void TeaStorage::MonitorLoop()
{
    vTaskDelay(pdMS_TO_TICKS(8000));

    while (true) {
        int64_t now = esp_timer_get_time();

        if (sun_timer_end_us_ > 0 && now >= sun_timer_end_us_) {
            sun_timer_end_us_ = 0;
            ESP_LOGI(TAG, "sun timer finished");
            Beep(5);
        }

        if (now - last_check_us_ >= 30000000) {
            last_check_us_ = now;
            float temperature = 0.0f;
            float humidity = 0.0f;
            if (ReadDht(temperature, humidity)) {
                bool bad = humidity > 60.0f || temperature < 20.0f || temperature > 25.0f;
                if (bad && now - last_alarm_us_ >= 600000000) {
                    last_alarm_us_ = now;
                    ESP_LOGI(TAG, "env alarm: temp %.1f humi %.1f", temperature, humidity);
                    Beep(3);
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

void TeaStorage::RegisterTools()
{
    auto &mcp = McpServer::GetInstance();

    mcp.AddTool("self.tea.get_status",
        "读取茶仓当前状态：温度、湿度、光照强度。温度湿度来自DHT11；光照来自光敏电阻，百分比越大代表日光越足。temperature_text、humidity_text、light_text 已经是阿拉伯数字，直接原样念（例如 26.2度、55%、70%），不要改成中文数字，也不要把读数拆成两个数。",
        PropertyList(),
        [this](const PropertyList &properties) -> ReturnValue {
            float temperature = 0.0f;
            float humidity = 0.0f;
            bool dht_ok = ReadDht(temperature, humidity);

            int light_raw = ReadLightRaw();
            int light_pct = LightPercent();

            cJSON *json = cJSON_CreateObject();
            cJSON_AddBoolToObject(json, "dht_ok", dht_ok);
            if (dht_ok) {
                double t = roundf(temperature * 10.0f) / 10.0f;
                int h = (int)(humidity + 0.5f);
                char temp_text[32];
                char humi_text[16];
                TempToText((float)t, temp_text, sizeof(temp_text));
                snprintf(humi_text, sizeof(humi_text), "%d%%", h);
                cJSON_AddNumberToObject(json, "temperature_c", t);
                cJSON_AddNumberToObject(json, "humidity_pct", h);
                cJSON_AddStringToObject(json, "temperature_text", temp_text);
                cJSON_AddStringToObject(json, "humidity_text", humi_text);
            }
            cJSON_AddNumberToObject(json, "light_raw", light_raw);
            cJSON_AddNumberToObject(json, "light_pct", light_pct);
            char light_text[16];
            snprintf(light_text, sizeof(light_text), "%d%%", light_pct);
            cJSON_AddStringToObject(json, "light_text", light_text);
            int64_t left = sun_timer_end_us_ > 0 ? (sun_timer_end_us_ - esp_timer_get_time()) / 1000000 : 0;
            if (left < 0) left = 0;
            cJSON_AddNumberToObject(json, "sun_timer_sec", (double)left);
            return json;
        });

    mcp.AddTool("self.tea.check_storage",
        "按福鼎白茶仓储标准评估当前是否适合存茶：相对湿度不超过60%，温度20到25摄氏度。返回结论和一句建议。回答里的温度和湿度用阿拉伯数字，例如 23.5度、58%，不要用中文数字。",
        PropertyList(),
        [this](const PropertyList &properties) -> ReturnValue {
            float temperature = 0.0f;
            float humidity = 0.0f;
            bool dht_ok = ReadDht(temperature, humidity);
            int light_pct = LightPercent();

            std::string level = "unknown";
            std::string advice;

            if (!dht_ok) {
                level = "unknown";
                advice = "温湿度传感器暂时没读到数据，检查一下DHT11的接线";
            } else {
                bool humi_ok = humidity <= 60.0f;
                bool temp_ok = temperature >= 20.0f && temperature <= 25.0f;
                if (humi_ok && temp_ok) {
                    level = "good";
                    advice = "温湿度都在白茶存放范围内，继续密封避光保存";
                } else if (!humi_ok && !temp_ok) {
                    level = "danger";
                    advice = "湿度超标而且温度也偏高，茶叶容易受潮变味，赶紧关盖加干燥剂，移到阴凉处";
                } else if (!humi_ok) {
                    level = "danger";
                    advice = "湿度超过60%，茶叶容易受潮，建议关盖加干燥剂或开抽湿";
                } else {
                    level = "warn";
                    advice = "温度偏离20到25度，建议移到阴凉通风处";
                }
            }

            cJSON *json = cJSON_CreateObject();
            cJSON_AddStringToObject(json, "status", level.c_str());
            cJSON_AddStringToObject(json, "advice", advice.c_str());
            cJSON_AddBoolToObject(json, "dht_ok", dht_ok);
            if (dht_ok) {
                double t = roundf(temperature * 10.0f) / 10.0f;
                int h = (int)(humidity + 0.5f);
                cJSON_AddNumberToObject(json, "temperature_c", t);
                cJSON_AddNumberToObject(json, "humidity_pct", h);
            }
            cJSON_AddNumberToObject(json, "light_pct", light_pct);
            return json;
        });

    mcp.AddTool("self.tea.check_sunlight",
        "用光敏电阻判断现在外面的日光够不够晒茶。光照百分比70以上算充足，40到70一般，40以下不足。返回光照百分比、结论和建议。百分比用阿拉伯数字念，例如 70%，不要用中文数字。",
        PropertyList(),
        [this](const PropertyList &properties) -> ReturnValue {
            int raw = ReadLightRaw();
            int pct = LightPercent();

            std::string level = "unknown";
            std::string advice;
            if (pct < 0) {
                advice = "光敏电阻没有读到数据，检查一下接线";
            } else if (pct >= kSunDryGoodPct) {
                level = "good";
                advice = "日光充足，可以摊开晒茶了，记得每半小时翻一次，别晒过头";
            } else if (pct >= kSunDryWeakPct) {
                level = "fair";
                advice = "有点太阳但不够透，晒茶会偏慢，可以再等等或者摊薄一点";
            } else {
                level = "poor";
                advice = "光照不足，现在不适合晒茶，建议改天或者继续室内萎凋";
            }

            cJSON *json = cJSON_CreateObject();
            cJSON_AddNumberToObject(json, "light_raw", raw);
            cJSON_AddNumberToObject(json, "light_pct", pct);
            cJSON_AddStringToObject(json, "level", level.c_str());
            cJSON_AddStringToObject(json, "advice", advice.c_str());
            return json;
        });

    mcp.AddTool("self.tea.calibrate_light",
        "光照标定，用来把光敏电阻的读数对齐到实际环境。用户把光敏电阻捂住说标记暗点时 point 传 0；把手伸到太阳下或强光里说标记亮点时 point 传 1；传 2 恢复默认。标定结果会存起来，断电不丢。",
        PropertyList({
            Property("point", kPropertyTypeInteger, 0, 0, 2)
        }),
        [this](const PropertyList &properties) -> ReturnValue {
            int point = properties["point"].value<int>();
            int raw = ReadLightRaw();
            if (raw < 0) {
                return false;
            }

            if (point == 0) {
                light_dark_raw_ = raw;
                if (light_bright_raw_ - light_dark_raw_ < kMinLightSpan) {
                    light_bright_raw_ = light_dark_raw_ + kMinLightSpan;
                }
            } else if (point == 1) {
                light_bright_raw_ = raw;
                if (light_bright_raw_ - light_dark_raw_ < kMinLightSpan) {
                    light_dark_raw_ = light_bright_raw_ - kMinLightSpan;
                }
                if (light_dark_raw_ < 0) {
                    light_dark_raw_ = 0;
                }
            } else {
                light_dark_raw_ = kDefaultDarkRaw;
                light_bright_raw_ = kDefaultBrightRaw;
            }

            SaveLightCal();

            cJSON *json = cJSON_CreateObject();
            cJSON_AddNumberToObject(json, "raw", raw);
            cJSON_AddNumberToObject(json, "dark_raw", light_dark_raw_);
            cJSON_AddNumberToObject(json, "bright_raw", light_bright_raw_);
            cJSON_AddNumberToObject(json, "light_pct", LightPercent());
            return json;
        });

    mcp.AddTool("self.tea.sun_timer",
        "晒茶计时提醒。白茶晒制每隔半小时要翻一次，用户说开始晒茶、定个提醒、半小时后叫我时调用。seconds 传秒数：5秒就传5，半小时传1800，实际范围1到7200；传0表示取消当前计时。到点设备会响五声提醒翻茶。",
        PropertyList({
            Property("seconds", kPropertyTypeInteger, 1800, 0, 7200)
        }),
        [this](const PropertyList &properties) -> ReturnValue {
            int seconds = properties["seconds"].value<int>();
            if (seconds <= 0) {
                sun_timer_end_us_ = 0;
                ESP_LOGI(TAG, "sun timer cancelled");
                return 0;
            }
            sun_timer_end_us_ = esp_timer_get_time() + (int64_t)seconds * 1000000;
            ESP_LOGI(TAG, "sun timer set: %d sec", seconds);
            return seconds;
        });

    mcp.AddTool("self.tea.beep",
        "蜂鸣器响几声提示，1到5声。",
        PropertyList({
            Property("times", kPropertyTypeInteger, 3, 1, 5)
        }),
        [this](const PropertyList &properties) -> ReturnValue {
            int times = properties["times"].value<int>();
            Beep(times);
            return times;
        });

    mcp.AddTool("self.tea.set_light_reverse",
        "光照方向校准。如果发现拿手遮住光敏电阻数值反而变大，说明接反了，调用本工具传 true 翻转；正常传 false。",
        PropertyList({
            Property("reverse", kPropertyTypeBoolean, false)
        }),
        [this](const PropertyList &properties) -> ReturnValue {
            light_reverse_ = properties["reverse"].value<bool>();
            return light_reverse_;
        });

    mcp.AddTool("self.tea.show_dashboard",
        "把屏幕切换成茶仓数据仪表板：四行显示温度、湿度、光照和存茶判断，同时返回这些数据。15秒后自动回到对话界面。用户说展示数据、看仪表板、把数据贴屏幕上时调用。",
        PropertyList(),
        [this](const PropertyList &properties) -> ReturnValue {
            float temperature = 0.0f;
            float humidity = 0.0f;
            bool dht_ok = ReadDht(temperature, humidity);
            int light_pct = LightPercent();

            char l1[32];
            char l2[32];
            char l3[32];
            char l4[32];
            if (dht_ok) {
                int t10 = (int)(temperature * 10.0f + 0.5f);
                int h = (int)(humidity + 0.5f);
                snprintf(l1, sizeof(l1), "TEMP %d.%dC", t10 / 10, t10 % 10);
                snprintf(l2, sizeof(l2), "HUMI %d%%", h);
                bool ok = humidity <= 60.0f && temperature >= 20.0f && temperature <= 25.0f;
                snprintf(l4, sizeof(l4), "STORE %s", ok ? "OK" : "WARN");
            } else {
                snprintf(l1, sizeof(l1), "TEMP --");
                snprintf(l2, sizeof(l2), "HUMI --");
                snprintf(l4, sizeof(l4), "STORE --");
            }
            snprintf(l3, sizeof(l3), "LIGHT %d%%", light_pct);

            auto display = Board::GetInstance().GetDisplay();
            if (display != nullptr) {
                display->ShowDashboard(l1, l2, l3, l4);
            }
            dashboard_until_us_ = esp_timer_get_time() + kDashboardHoldUs;

            cJSON *json = cJSON_CreateObject();
            cJSON_AddBoolToObject(json, "dashboard_shown", display != nullptr);
            cJSON_AddBoolToObject(json, "dht_ok", dht_ok);
            if (dht_ok) {
                double t = roundf(temperature * 10.0f) / 10.0f;
                cJSON_AddNumberToObject(json, "temperature_c", t);
                cJSON_AddNumberToObject(json, "humidity_pct", (int)(humidity + 0.5f));
            }
            cJSON_AddNumberToObject(json, "light_pct", light_pct);
            return json;
        });

    mcp.AddTool("self.tea.hide_dashboard",
        "收起茶仓数据仪表板，回到正常的对话界面。",
        PropertyList(),
        [this](const PropertyList &properties) -> ReturnValue {
            auto display = Board::GetInstance().GetDisplay();
            if (display != nullptr) {
                display->HideDashboard();
            }
            dashboard_until_us_ = 0;
            return true;
        });
}
