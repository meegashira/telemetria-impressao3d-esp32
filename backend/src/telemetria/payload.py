"""Interpretação dos tópicos e do payload JSON publicados pelo nó sensor.

O formato está documentado em README.md ("Formato das mensagens MQTT").
Este módulo é lógica pura: não depende de broker nem de banco, por isso é
testado diretamente com pytest.
"""

import json
from dataclasses import dataclass
from typing import Any


class PayloadError(ValueError):
    """Mensagem fora do formato esperado."""


# Modos de envio (fluxos) de um mesmo nó. No tópico MQTT, o modo vem como
# sufixo do id (<nó>-deadband, <nó>-sdt; sem sufixo = bruto); no banco, nó e
# modo ficam em colunas separadas (node_id, stream).
STREAM_SUFFIXES = {"-deadband": "deadband", "-sdt": "sdt"}


@dataclass(frozen=True)
class Topic:
    node_id: str
    stream: str  # "bruto", "deadband" ou "sdt"
    kind: str    # "state" ou "status"


def split_device_id(device_id: str) -> tuple[str, str]:
    """esp32-E6E65C-sdt -> ("esp32-E6E65C", "sdt"); sem sufixo -> modo "bruto"."""
    for suffix, stream in STREAM_SUFFIXES.items():
        if device_id.endswith(suffix) and len(device_id) > len(suffix):
            return device_id[: -len(suffix)], stream
    return device_id, "bruto"


def parse_topic(topic: str, prefix: str) -> Topic:
    """Separa <prefixo>/<id>/<tipo>. Levanta PayloadError se não casar."""
    parts = topic.split("/")
    if len(parts) != 3 or parts[0] != prefix or not parts[1]:
        raise PayloadError(f"tópico inesperado: {topic!r}")
    if parts[2] not in ("state", "status"):
        raise PayloadError(f"tipo de tópico desconhecido: {parts[2]!r}")
    node_id, stream = split_device_id(parts[1])
    return Topic(node_id=node_id, stream=stream, kind=parts[2])


# Campo do JSON -> tipo esperado. "int" aceita só inteiros; "number" aceita
# inteiro ou decimal. Todos aceitam null, exceto os obrigatórios.
READING_FIELDS: dict[str, str] = {
    "pm1": "int",
    "pm25": "int",
    "pm10": "int",
    "count_03um": "int",
    "temperature": "number",
    "humidity": "number",
    "hcho": "number",
    "iqar": "int",
    "voc_index": "int",
    "nox_index": "int",
    "sraw_voc": "int",
    "sraw_nox": "int",
    "uptime_s": "int",
    "rssi": "int",
}

# Campos opcionais que não viram coluna própria, mas mudam a interpretação.
# age_ms: há quanto tempo (ms) a leitura foi feita; o SDT envia a amostra
# anterior, então o horário da leitura é "recebimento - age_ms".
MAX_AGE_MS = 3_600_000  # 1 h: mais que isso indica erro no dispositivo

# Precisam estar presentes no JSON, mas podem ser null: o firmware publica null
# nos campos do PMS5003ST quando ele está sem leitura recente (falha de comunicação).
REQUIRED_FIELDS = ("pm1", "pm25", "pm10")


def _check_type(name: str, value: Any, kind: str) -> None:
    # bool é subclasse de int em Python; true/false não são valores válidos aqui.
    if isinstance(value, bool):
        raise PayloadError(f"campo {name!r} não pode ser booleano")
    if kind == "int" and not isinstance(value, int):
        raise PayloadError(f"campo {name!r} deve ser inteiro, veio {value!r}")
    if kind == "number" and not isinstance(value, (int, float)):
        raise PayloadError(f"campo {name!r} deve ser numérico, veio {value!r}")


def parse_age_ms(data: dict[str, Any]) -> int:
    """Lê o age_ms opcional (0 se ausente). Levanta PayloadError se inválido."""
    age = data.get("age_ms")
    if age is None:
        return 0
    if isinstance(age, bool) or not isinstance(age, int) or not 0 <= age <= MAX_AGE_MS:
        raise PayloadError(f"age_ms inválido: {age!r} (inteiro de 0 a {MAX_AGE_MS})")
    return age


def parse_reading(raw: bytes) -> tuple[dict[str, Any], dict[str, Any]]:
    """Valida o JSON de uma leitura.

    Retorna (campos, json_completo): "campos" tem uma entrada para cada campo de
    READING_FIELDS (None quando ausente ou null); "json_completo" é o objeto
    recebido, guardado inteiro no banco. Campos desconhecidos são aceitos e só
    aparecem no json_completo.
    """
    try:
        data = json.loads(raw)
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise PayloadError(f"JSON inválido: {exc}") from exc
    if not isinstance(data, dict):
        raise PayloadError("o payload deve ser um objeto JSON")

    for name in REQUIRED_FIELDS:
        if name not in data:
            raise PayloadError(f"campo obrigatório ausente: {name!r}")

    parse_age_ms(data)  # valida já aqui; o valor é usado pelo service

    fields: dict[str, Any] = {}
    for name, kind in READING_FIELDS.items():
        value = data.get(name)
        if value is not None:
            _check_type(name, value, kind)
        fields[name] = value
    return fields, data


def parse_status(raw: bytes) -> str:
    """Valida o payload do tópico status ("online" ou "offline")."""
    try:
        status = raw.decode("utf-8").strip()
    except UnicodeDecodeError as exc:
        raise PayloadError("status não é texto UTF-8") from exc
    if status not in ("online", "offline"):
        raise PayloadError(f"status desconhecido: {status!r}")
    return status
