import json
from datetime import datetime, timezone

from telemetria.service import Ingestor, Result

AGORA = datetime(2026, 11, 19, 12, 0, tzinfo=timezone.utc)


class FakeStore:
    def __init__(self, falhar: bool = False):
        self.readings = []
        self.statuses = []
        self.alerts = []
        self.falhar = falhar

    def insert_reading(self, time, node_id, stream, fields, payload):
        if self.falhar:
            raise RuntimeError("banco fora do ar")
        self.readings.append((time, node_id, stream, fields, payload))

    def insert_status(self, time, node_id, status):
        if self.falhar:
            raise RuntimeError("banco fora do ar")
        self.statuses.append((time, node_id, status))

    def insert_alert(self, event, sent):
        self.alerts.append((event, sent))


def make(store=None):
    store = store or FakeStore()
    return Ingestor(store, "esp32", clock=lambda: AGORA), store


def test_leitura_gravada_com_horario_de_recebimento():
    ingestor, store = make()
    msg = json.dumps({"pm1": 1, "pm25": 2, "pm10": 3}).encode()
    assert ingestor.handle("esp32/dev1/state", msg) == Result.READING_SAVED
    time, node_id, stream, fields, _ = store.readings[0]
    assert (time, node_id, stream, fields["pm25"]) == (AGORA, "dev1", "bruto", 2)


def test_status_gravado():
    ingestor, store = make()
    assert ingestor.handle("esp32/dev1/status", b"offline") == Result.STATUS_SAVED
    assert store.statuses == [(AGORA, "dev1", "offline")]


def test_status_retido_nao_e_gravado():
    ingestor, store = make()
    assert ingestor.handle("esp32/dev1/status", b"online", retain=True) == Result.RETAINED_STATUS_SKIPPED
    assert store.statuses == []


def test_mensagem_invalida_nao_grava():
    ingestor, store = make()
    assert ingestor.handle("esp32/dev1/state", b"lixo") == Result.INVALID
    assert ingestor.handle("outro/dev1/state", b"{}") == Result.INVALID
    assert store.readings == []


def test_erro_no_banco_nao_derruba_o_servico():
    ingestor, _ = make(FakeStore(falhar=True))
    msg = json.dumps({"pm1": 1, "pm25": 2, "pm10": 3}).encode()
    assert ingestor.handle("esp32/dev1/state", msg) == Result.STORE_ERROR


def test_mensagem_vazia_ignorada():
    ingestor, store = make()
    assert ingestor.handle("esp32/dev1/status", b"", retain=True) == Result.EMPTY_IGNORED
    assert store.statuses == []


def test_age_ms_volta_o_horario_da_leitura():
    from datetime import timedelta
    ingestor, store = make()
    msg = json.dumps({"pm1": 1, "pm25": 2, "pm10": 3, "age_ms": 10000}).encode()
    assert ingestor.handle("esp32/dev1-sdt/state", msg) == Result.READING_SAVED
    time, node_id, stream, _, _ = store.readings[0]
    assert (node_id, stream) == ("dev1", "sdt")
    assert time == AGORA - timedelta(seconds=10)


def test_alerta_registrado_e_nao_enviado():
    from telemetria.alerts import AlertEngine
    store = FakeStore()
    ingestor = Ingestor(store, "esp32", clock=lambda: AGORA, alerts=AlertEngine())
    msg = json.dumps({"pm1": 1, "pm25": 2, "pm10": 3, "hcho": 2.6}).encode()
    assert ingestor.handle("esp32/dev1/state", msg) == Result.READING_SAVED
    (event, sent), = store.alerts
    assert (event.rule, event.state, sent) == ("hcho_pico", "alerta", False)


def test_alerta_so_no_fluxo_bruto():
    from telemetria.alerts import AlertEngine
    store = FakeStore()
    ingestor = Ingestor(store, "esp32", clock=lambda: AGORA, alerts=AlertEngine())
    msg = json.dumps({"pm1": 1, "pm25": 2, "pm10": 3, "hcho": 2.6}).encode()
    ingestor.handle("esp32/dev1-deadband/state", msg)
    assert store.alerts == []


class FakeNotificador:
    def __init__(self):
        self.eventos = []

    def submeter(self, event):
        self.eventos.append(event)


def test_alerta_vai_para_o_notificador_quando_envio_ligado():
    from telemetria.alerts import AlertEngine

    store, notif = FakeStore(), FakeNotificador()
    ingestor = Ingestor(store, "esp32", clock=lambda: AGORA, alerts=AlertEngine(), notificador=notif)
    msg = json.dumps({"pm1": 1, "pm25": 2, "pm10": 3, "hcho": 3.0}).encode()
    ingestor.handle("esp32/dev1/state", msg)
    assert [e.rule for e in notif.eventos] == ["hcho_pico"]
    assert store.alerts == []  # quem grava é o notificador, depois de enviar
