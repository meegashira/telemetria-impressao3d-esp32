import json

import pytest

from telemetria.payload import PayloadError, parse_reading, parse_status, parse_topic

# Exemplo do payload documentado em README.md.
EXEMPLO = {
    "pm1": 3, "pm25": 5, "pm10": 6, "count_03um": 612, "temperature": 24.8,
    "humidity": 55.2, "hcho": 0.012, "iqar": 13, "voc_index": 102, "nox_index": 1,
    "sraw_voc": 29871, "sraw_nox": 15320, "uptime_s": 3605, "rssi": -61,
}


def encode(obj) -> bytes:
    return json.dumps(obj).encode()


def test_topico_state():
    t = parse_topic("esp32/esp32-A1B2C3/state", "esp32")
    assert (t.node_id, t.stream, t.kind) == ("esp32-A1B2C3", "bruto", "state")


@pytest.mark.parametrize("id_no_topico,no,modo", [
    ("esp32-E6E65C", "esp32-E6E65C", "bruto"),
    ("esp32-E6E65C-deadband", "esp32-E6E65C", "deadband"),
    ("esp32-E6E65C-sdt", "esp32-E6E65C", "sdt"),
    ("-sdt", "-sdt", "bruto"),            # só o sufixo: não é um modo
])
def test_topico_separa_no_e_modo(id_no_topico, no, modo):
    t = parse_topic(f"esp32/{id_no_topico}/state", "esp32")
    assert (t.node_id, t.stream) == (no, modo)


def test_topico_status():
    assert parse_topic("esp32/dev/status", "esp32").kind == "status"


@pytest.mark.parametrize("topico", [
    "outro/dev/state",          # prefixo errado
    "esp32/dev",             # níveis a menos
    "esp32/dev/state/x",     # níveis a mais
    "esp32//state",          # id vazio
    "esp32/dev/comando",     # tipo desconhecido
])
def test_topico_invalido(topico):
    with pytest.raises(PayloadError):
        parse_topic(topico, "esp32")


def test_leitura_completa():
    fields, data = parse_reading(encode(EXEMPLO))
    assert fields == EXEMPLO
    assert data == EXEMPLO


def test_campos_null_e_ausentes_viram_none():
    # Enquanto o SGP41 aprende, o firmware publica null nos índices.
    msg = {"pm1": 1, "pm25": 2, "pm10": 3, "voc_index": None}
    fields, _ = parse_reading(encode(msg))
    assert fields["voc_index"] is None
    assert fields["hcho"] is None
    assert fields["pm25"] == 2


def test_campo_desconhecido_fica_so_no_json():
    msg = {**EXEMPLO, "ts": 1795123456}
    fields, data = parse_reading(encode(msg))
    assert "ts" not in fields
    assert data["ts"] == 1795123456


def test_pms_campos_null():
    # PMS sem leitura recente: o firmware manda null nos campos dele, e o
    # restante (SGP41, saúde do nó) continua valendo.
    pms = ("pm1", "pm25", "pm10", "count_03um", "temperature", "humidity", "hcho", "iqar")
    msg = {**EXEMPLO, **{k: None for k in pms}}
    fields, data = parse_reading(encode(msg))
    assert all(fields[k] is None for k in pms)
    assert fields["voc_index"] == EXEMPLO["voc_index"]
    assert fields["uptime_s"] == EXEMPLO["uptime_s"]


@pytest.mark.parametrize("campo", ["pm1", "pm25", "pm10"])
def test_campo_obrigatorio_ausente(campo):
    msg = {k: v for k, v in EXEMPLO.items() if k != campo}
    with pytest.raises(PayloadError):
        parse_reading(encode(msg))


@pytest.mark.parametrize("campo,valor", [
    ("pm25", 5.5),       # inteiro esperado
    ("pm25", "5"),       # string
    ("pm25", True),      # booleano
    ("hcho", "0.01"),    # numérico esperado
])
def test_tipo_errado(campo, valor):
    with pytest.raises(PayloadError):
        parse_reading(encode({**EXEMPLO, campo: valor}))


def test_numero_inteiro_aceito_em_campo_decimal():
    fields, _ = parse_reading(encode({**EXEMPLO, "temperature": 25}))
    assert fields["temperature"] == 25


@pytest.mark.parametrize("raw", [b"", b"{", b"[1, 2]", b"\xff\xfe", b"null"])
def test_json_invalido(raw):
    with pytest.raises(PayloadError):
        parse_reading(raw)


def test_status():
    assert parse_status(b"online") == "online"
    assert parse_status(b"offline\n") == "offline"
    with pytest.raises(PayloadError):
        parse_status(b"ligado")


def test_age_ms_opcional_e_validado():
    from telemetria.payload import parse_age_ms
    assert parse_age_ms({}) == 0
    assert parse_age_ms({"age_ms": 10012}) == 10012
    for invalido in (-1, 1.5, "10", True, 3_600_001):
        with pytest.raises(PayloadError):
            parse_reading(encode({**EXEMPLO, "age_ms": invalido}))
