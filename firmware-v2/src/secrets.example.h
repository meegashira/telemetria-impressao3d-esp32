// Credenciais de rede e MQTT - preencha com os seus dados.
// Não compartilhe este arquivo.
#pragma once

#define WIFI_SSID      ""
#define WIFI_PASSWORD  ""

// Exemplos: "mqtt://192.168.1.10:1883"  ou  "mqtts://broker.exemplo.com:8883"
#define MQTT_BROKER_URI ""
#define MQTT_USERNAME   ""   // deixe "" se o broker não exige login
#define MQTT_PASSWORD   ""

// Tópicos: <prefixo>/<id do dispositivo>/state  e  .../status
#define MQTT_TOPIC_PREFIX ""   // ex.: "esp32" (igual ao MQTT_TOPIC_PREFIX do .env)
