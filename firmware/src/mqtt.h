// MQTT-клиент для публикации данных в брокер.
//
// Публикует:
//   solar/bms/soc           — 54.2
//   solar/bms/voltage       — 54.07
//   solar/bms/current       — -12.5
//   solar/bms/power         — -675
//   solar/bms/cells         — [3600,3601,...] (JSON-массив)
//   solar/inv/pv_w          — 1250
//   solar/inv/out_w         — 800
//   solar/inv/grid_w        — 0
//   solar/inv/mode          — 2
//   solar/weather/pv0       — 3.3
//   solar/weather/pv1       — 5.1
//   solar/weather/cloud     — 72
//
// Подписка:
//   solar/+/set             — ручное переключение (opp, chp)
//
// Настройки: broker, port, topic_prefix, user, pass.
// Публикация раз в 60 секунд, reconnect раз в 10 секунд.
#pragma once
#include <Arduino.h>

void   mqttStart();
void   mqttLoop();
bool   mqttConnected();
void   mqttPublishAll();     // форсировать публикацию

// Настройки
struct MqttCfg {
    char broker[64]   = "";
    uint16_t port     = 1883;
    char topic[32]    = "solar";
    char user[32]     = "";
    char pass[32]     = "";
};

const MqttCfg& mqttCfg();
MqttCfg& mqttCfgMutable();  // для записи настроек
void mqttCfgSave();
