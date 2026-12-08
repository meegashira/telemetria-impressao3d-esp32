#!/bin/sh
# Gera o arquivo de senhas e a ACL do Mosquitto a partir das variáveis de
# ambiente e inicia o broker. Executado a cada inicialização do contêiner.
set -eu

: "${MQTT_TOPIC_PREFIX:?defina MQTT_TOPIC_PREFIX no .env}"
: "${MQTT_DEVICE_USER:?defina MQTT_DEVICE_USER no .env}"
: "${MQTT_DEVICE_PASSWORD:?defina MQTT_DEVICE_PASSWORD no .env}"
: "${MQTT_BACKEND_USER:?defina MQTT_BACKEND_USER no .env}"
: "${MQTT_BACKEND_PASSWORD:?defina MQTT_BACKEND_PASSWORD no .env}"

GEN=/mosquitto/gen
mkdir -p "$GEN"
umask 077

# Senhas (hash gerado pelo próprio mosquitto_passwd).
mosquitto_passwd -c -b "$GEN/passwd" "$MQTT_DEVICE_USER" "$MQTT_DEVICE_PASSWORD"
mosquitto_passwd -b "$GEN/passwd" "$MQTT_BACKEND_USER" "$MQTT_BACKEND_PASSWORD"

# ACL:
# - cada nó sensor só publica nos próprios tópicos: %c é o client_id, que o
#   firmware define igual ao id do dispositivo (<prefixo>/<id>/state e /status),
#   mais os fluxos do processamento de borda (<id>-deadband e <id>-sdt);
# - o backend só lê.
cat > "$GEN/acl" <<ACL
pattern write ${MQTT_TOPIC_PREFIX}/%c/state
pattern write ${MQTT_TOPIC_PREFIX}/%c/status
pattern write ${MQTT_TOPIC_PREFIX}/%c-deadband/state
pattern write ${MQTT_TOPIC_PREFIX}/%c-sdt/state

user ${MQTT_BACKEND_USER}
topic read ${MQTT_TOPIC_PREFIX}/#
ACL

chown -R mosquitto:mosquitto "$GEN"
exec /usr/sbin/mosquitto -c /mosquitto/config/mosquitto.conf
