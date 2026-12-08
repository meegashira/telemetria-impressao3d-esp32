"""Envio automático dos alertas: tudo com funções falsas, sem rede."""

from datetime import datetime, timezone

from telemetria import notificador
from telemetria.alerts import AlertEvent
from telemetria.notificador import Notificador, assunto, criar_envio

AGORA = datetime(2026, 12, 5, 12, 0, tzinfo=timezone.utc)
EVENTO = AlertEvent(AGORA, "esp32-E6E65C", "pm25_5min", "alerta", 40.0, 35.0,
                    "ALERTA esp32-E6E65C: PM2,5 (média 5 min) = 40,0, acima de 35,0 µg/m³")

SMTP_OK = {"SMTP_HOST": "smtp.exemplo", "SMTP_USER": "eu@exemplo", "SMTP_PASSWORD": "x",
           "ALERTA_EMAIL_PARA": "eu@exemplo"}


def test_assunto_usa_o_inicio_da_mensagem():
    assert assunto(EVENTO) == "[Telemetria] ALERTA esp32-E6E65C"


def test_envio_desligado_por_padrao():
    assert criar_envio(SMTP_OK) is None
    assert criar_envio({**SMTP_OK, "ALERTAS_ENVIAR": "nao"}) is None


def test_envio_ligado_sem_credenciais_fica_desligado():
    assert criar_envio({"ALERTAS_ENVIAR": "sim"}) is None
    assert criar_envio({**SMTP_OK, "ALERTAS_ENVIAR": "sim", "ALERTAS_CANAL": "pombo"}) is None


def test_envio_por_email_usa_assunto_e_mensagem(monkeypatch):
    enviados = []
    monkeypatch.setattr(notificador.email_alerta, "send",
                        lambda cfg, subject, body: enviados.append((cfg.host, subject, body)) or (True, "ok"))
    enviar = criar_envio({**SMTP_OK, "ALERTAS_ENVIAR": "sim"})
    assert enviar(EVENTO) == (True, "ok")
    assert enviados == [("smtp.exemplo", "[Telemetria] ALERTA esp32-E6E65C", EVENTO.message)]


def test_notificador_envia_e_registra_com_o_resultado():
    registrados = []
    n = Notificador(lambda e: (True, "ok"), lambda e, sent: registrados.append((e.rule, sent)))
    n.submeter(EVENTO)
    n.aguardar()
    assert registrados == [("pm25_5min", True)]


def test_falha_no_envio_registra_como_nao_enviado():
    registrados = []

    def quebra(event):
        raise OSError("sem rede")

    n = Notificador(quebra, lambda e, sent: registrados.append(sent))
    n.submeter(EVENTO)
    n.submeter(EVENTO)
    n.aguardar()
    assert registrados == [False, False]  # a thread continua viva depois do erro
