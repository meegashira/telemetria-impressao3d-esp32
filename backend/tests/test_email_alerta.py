"""Envio por e-mail sem rede: o smtplib é substituído por um falso."""

import smtplib

from telemetria import email_alerta

ENV = {"SMTP_HOST": "smtp.exemplo.com", "SMTP_PORT": "587", "SMTP_USER": "tcc@exemplo.com",
       "SMTP_PASSWORD": "senha-de-app", "ALERTA_EMAIL_PARA": "eu@exemplo.com, orientador@exemplo.com"}


class FakeSMTP:
    instancias = []

    def __init__(self, host, port, timeout=None, context=None):
        self.host, self.port = host, port
        self.passos = []
        self.enviadas = []
        FakeSMTP.instancias.append(self)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        return False

    def starttls(self, context=None):
        self.passos.append("starttls")

    def login(self, user, password):
        self.passos.append(("login", user))
        if password != "senha-de-app":
            raise smtplib.SMTPAuthenticationError(535, b"recusado")

    def send_message(self, msg):
        self.enviadas.append(msg)


def test_config_incompleta_vira_none():
    assert email_alerta.SmtpConfig.from_env({}) is None
    assert email_alerta.SmtpConfig.from_env({**ENV, "SMTP_PASSWORD": ""}) is None


def test_mensagem_com_varios_destinatarios():
    cfg = email_alerta.SmtpConfig.from_env(ENV)
    msg = email_alerta.build_message(cfg, "[Telemetria] Teste", "corpo")
    assert msg["To"] == "eu@exemplo.com, orientador@exemplo.com"
    assert msg["From"] == "tcc@exemplo.com"
    assert msg.get_content().strip() == "corpo"


def test_envio_com_starttls(monkeypatch):
    FakeSMTP.instancias.clear()
    monkeypatch.setattr(smtplib, "SMTP", FakeSMTP)
    ok, info = email_alerta.send(email_alerta.SmtpConfig.from_env(ENV), "assunto", "corpo")
    assert ok and "eu@exemplo.com" in info
    srv, = FakeSMTP.instancias
    assert srv.passos == ["starttls", ("login", "tcc@exemplo.com")]
    assert srv.enviadas[0]["Subject"] == "assunto"


def test_porta_465_usa_ssl(monkeypatch):
    FakeSMTP.instancias.clear()
    monkeypatch.setattr(smtplib, "SMTP_SSL", FakeSMTP)
    ok, _ = email_alerta.send(email_alerta.SmtpConfig.from_env({**ENV, "SMTP_PORT": "465"}), "a", "b")
    assert ok and FakeSMTP.instancias[0].passos == [("login", "tcc@exemplo.com")]


def test_login_recusado_sem_mostrar_senha(monkeypatch):
    monkeypatch.setattr(smtplib, "SMTP", FakeSMTP)
    ok, info = email_alerta.send(email_alerta.SmtpConfig.from_env({**ENV, "SMTP_PASSWORD": "errada"}), "a", "b")
    assert not ok and "senha de app" in info and "errada" not in info
