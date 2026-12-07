// MQTT-клиент: ESP-MQTT из ESP-IDF (встроен в Arduino-ядро).
//
// Публикует данные BMS, инвертора, погоды. Подписывается на команды управления.
// Без TLS для локальных брокеров (Home Assistant, mosquitto).
#include "mqtt.h"
#include "state.h"
#include "weather.h"
#include "cfg.h"
#include <mqtt_client.h>
#include <nvs_flash.h>
#include <Preferences.h>

static esp_mqtt_client_handle_t s_client = nullptr;
static bool s_connected = false;
static uint32_t s_lastPub = 0;
static uint32_t s_reconnectAt = 0;

// ------------------------------------------------------------------ настройки

static MqttCfg s_cfg;

MqttCfg& mqttCfgMutable() { return s_cfg; }
const MqttCfg& mqttCfg() { return s_cfg; }

static void cfgLoad() {
    Preferences p;
    p.begin("mqtt", true);
    s_cfg.broker[0] = '\0';
    s_cfg.topic[0] = '\0';
    s_cfg.user[0] = '\0';
    s_cfg.pass[0] = '\0';
    p.getString("b", s_cfg.broker, sizeof(s_cfg.broker));
    p.getString("t", s_cfg.topic, sizeof(s_cfg.topic));
    p.getString("u", s_cfg.user, sizeof(s_cfg.user));
    p.getString("p", s_cfg.pass, sizeof(s_cfg.pass));
    s_cfg.port = p.getUShort("po", 1883);
    p.end();
}

void mqttCfgSave() {
    Preferences p;
    p.begin("mqtt", false);
    p.putString("b", s_cfg.broker);
    p.putString("t", s_cfg.topic);
    p.putString("u", s_cfg.user);
    p.putString("p", s_cfg.pass);
    p.putUShort("po", s_cfg.port);
    p.end();
}

// ------------------------------------------------------------------ MQTT

static String makeTopic(const char* leaf) {
    String t = s_cfg.topic;
    if (t.length() && t[t.length() - 1] != '/') t += '/';
    return t + leaf;
}

static void pub(const char* topic, const char* payload, bool retained = false) {
    if (!s_client || !s_connected) return;
    int id = esp_mqtt_client_publish(s_client, topic, payload, strlen(payload), 0, retained ? 1 : 0);
    (void)id;
}

static void publishBms() {
    BmsState b = stateSnapshot();
    char buf[128];

    snprintf(buf, sizeof(buf), "%.1f", b.socKnown ? b.soc : -1);
    pub(makeTopic("bms/soc").c_str(), buf);

    snprintf(buf, sizeof(buf), "%.2f", b.voltage);
    pub(makeTopic("bms/voltage").c_str(), buf);

    snprintf(buf, sizeof(buf), "%.1f", b.current);
    pub(makeTopic("bms/current").c_str(), buf);

    snprintf(buf, sizeof(buf), "%d", b.power());
    pub(makeTopic("bms/power").c_str(), buf);

    // Cells — JSON массив
    String cells;
    cells.reserve(256);
    cells += "[";
    for (uint8_t i = 0; i < b.cellCount && i < 48; i++) {
        if (i) cells += ',';
        cells += String(b.cellMv[i]);
    }
    cells += ']';
    pub(makeTopic("bms/cells").c_str(), cells.c_str());

    // Temps
    String temps;
    temps.reserve(64);
    temps += "[";
    for (uint8_t i = 0; i < b.tempCount && i < 8; i++) {
        if (i) temps += ',';
        temps += String(b.cellTemp[i]);
    }
    temps += ']';
    pub(makeTopic("bms/temps").c_str(), temps.c_str());
}

static void publishInv() {
    InvState v = invSnapshot();
    char buf[64];

    snprintf(buf, sizeof(buf), "%d", v.pvW);
    pub(makeTopic("inv/pv_w").c_str(), buf);

    snprintf(buf, sizeof(buf), "%d", v.outW);
    pub(makeTopic("inv/out_w").c_str(), buf);

    snprintf(buf, sizeof(buf), "%d", v.gridW);
    pub(makeTopic("inv/grid_w").c_str(), buf);

    snprintf(buf, sizeof(buf), "%d", v.mode);
    pub(makeTopic("inv/mode").c_str(), buf);

    snprintf(buf, sizeof(buf), "%d", v.prioOut);
    pub(makeTopic("inv/opp").c_str(), buf);

    snprintf(buf, sizeof(buf), "%d", v.prioChg);
    pub(makeTopic("inv/chp").c_str(), buf);
}

static void publishWeather() {
    char buf[32];
    snprintf(buf, sizeof(buf), "%.1f", weatherPvKwh(0));
    pub(makeTopic("weather/pv0").c_str(), buf);

    snprintf(buf, sizeof(buf), "%.1f", weatherPvKwh(1));
    pub(makeTopic("weather/pv1").c_str(), buf);

    float cr = weatherCloudRatio();
    snprintf(buf, sizeof(buf), "%d", (int)cr);
    pub(makeTopic("weather/cloud").c_str(), buf);
}

void mqttPublishAll() {
    publishBms();
    publishInv();
    publishWeather();
}

// ------------------------------------------------------------------ callbacks

static void onEvent(void* handler_args, esp_event_base_t base, int32_t event_id, void* event_data) {
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;
    esp_mqtt_client_handle_t client = s_client;
    (void)base;
    (void)handler_args;

    if (event && event->event_id == MQTT_EVENT_CONNECTED) {
        s_connected = true;
        s_lastPub = 0;
        s_reconnectAt = 0;
        mqttPublishAll();
    } else if (event && event->event_id == MQTT_EVENT_DISCONNECTED) {
        s_connected = false;
    }
}

// ------------------------------------------------------------------ старт/стоп

void mqttStart() {
    cfgLoad();
    if (s_cfg.broker[0] == '\0') return; // MQTT не настроен

    if (s_client) {
        esp_mqtt_client_destroy(s_client);
        s_client = nullptr;
    }

    String uri = "mqtt://";
    if (s_cfg.user[0]) {
        uri += String(s_cfg.user);
        uri += ':';
        uri += String(s_cfg.pass);
        uri += '@';
    }
    uri += s_cfg.broker;
    uri += ':';
    uri += String(s_cfg.port);

    esp_mqtt_client_config_t cfg = {};
    cfg.broker.address.uri = uri.c_str();
    cfg.credentials.username = s_cfg.user[0] ? s_cfg.user : nullptr;
    cfg.credentials.authentication.password = s_cfg.pass[0] ? s_cfg.pass : nullptr;

    s_client = esp_mqtt_client_init(&cfg);
    if (!s_client) return;

    esp_mqtt_client_register_event(s_client, MQTT_EVENT_CONNECTED, onEvent, nullptr);
    esp_mqtt_client_register_event(s_client, MQTT_EVENT_DISCONNECTED, onEvent, nullptr);
    esp_mqtt_client_start(s_client);
}

void mqttLoop() {
    if (!s_client) return;

    // Reconnect: если отключились — пробуем через 10 секунд
    if (!s_connected && s_cfg.broker[0] != '\0') {
        if (millis() - s_reconnectAt > 10000) {
            s_reconnectAt = millis();
            esp_mqtt_client_start(s_client);
        }
        return;
    }

    // Публикация раз в 60 секунд
    if (s_connected && millis() - s_lastPub > 60000) {
        s_lastPub = millis();
        mqttPublishAll();
    }
}

bool mqttConnected() { return s_connected; }
