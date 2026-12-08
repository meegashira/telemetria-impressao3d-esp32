"""Configuração do backend, lida de variáveis de ambiente (ver ../.env.example)."""

import os
from dataclasses import dataclass


@dataclass(frozen=True)
class Config:
    mqtt_host: str
    mqtt_port: int
    mqtt_user: str
    mqtt_password: str
    mqtt_client_id: str
    topic_prefix: str
    database_url: str
    log_level: str
    log_file: str | None  # None: log só na saída padrão


def _required(name: str) -> str:
    value = os.environ.get(name, "")
    if not value:
        raise SystemExit(f"variável de ambiente obrigatória ausente: {name}")
    return value


def load_config() -> Config:
    return Config(
        mqtt_host=_required("MQTT_HOST"),
        mqtt_port=int(os.environ.get("MQTT_PORT", "1883")),
        mqtt_user=_required("MQTT_USER"),
        mqtt_password=_required("MQTT_PASSWORD"),
        mqtt_client_id=os.environ.get("MQTT_CLIENT_ID", "telemetria-backend"),
        topic_prefix=_required("MQTT_TOPIC_PREFIX"),
        database_url=_required("DATABASE_URL"),
        log_level=os.environ.get("LOG_LEVEL", "INFO"),
        log_file=os.environ.get("LOG_FILE") or None,
    )
