"""Envio automático dos alertas das regras.

Cada evento de alerta (ver alerts.py) entra numa fila e é enviado por uma
thread separada, para que a espera do servidor de e-mail (até 20 s) não trave
a recepção das mensagens MQTT. Depois do envio, o evento é gravado na tabela
alerts com sent = true (enviado) ou false (falhou).

Ligado por ALERTAS_ENVIAR=sim no .env. Canal em ALERTAS_CANAL: "email"
(padrão e único; SMTP_* e ALERTA_EMAIL_PARA). Sem ALERTAS_ENVIAR=sim,
ou sem as credenciais do canal, os alertas continuam só registrados.
"""

import logging
import queue
import threading
from typing import Callable

from . import email_alerta
from .alerts import AlertEvent

log = logging.getLogger("telemetria.notificador")

Enviar = Callable[[AlertEvent], tuple[bool, str]]
Registrar = Callable[[AlertEvent, bool], None]


def assunto(event: AlertEvent) -> str:
    """Assunto do e-mail: a primeira parte da mensagem, até o ':'."""
    return "[Telemetria] " + event.message.split(":", 1)[0]


def criar_envio(env: dict[str, str]) -> Enviar | None:
    """Função de envio do canal configurado, ou None se o envio estiver desligado."""
    if env.get("ALERTAS_ENVIAR", "nao").strip().lower() != "sim":
        return None
    canal = env.get("ALERTAS_CANAL", "email").strip().lower() or "email"
    if canal == "email":
        cfg = email_alerta.SmtpConfig.from_env(env)
        if cfg is None:
            log.error("ALERTAS_ENVIAR=sim, mas faltam SMTP_* ou ALERTA_EMAIL_PARA; alertas só registrados")
            return None
        return lambda event: email_alerta.send(cfg, assunto(event), event.message)
    log.error("ALERTAS_CANAL desconhecido: %r (use email); alertas só registrados", canal)
    return None


class Notificador:
    """Fila de envio com uma thread: envia cada alerta e depois o registra."""

    def __init__(self, enviar: Enviar, registrar: Registrar):
        self._enviar = enviar
        self._registrar = registrar
        self._fila: queue.Queue[AlertEvent] = queue.Queue()
        threading.Thread(target=self._laco, name="envio-alertas", daemon=True).start()

    def submeter(self, event: AlertEvent) -> None:
        self._fila.put(event)

    def aguardar(self) -> None:
        """Espera a fila esvaziar (usado nos testes)."""
        self._fila.join()

    def _laco(self) -> None:
        while True:
            event = self._fila.get()
            try:
                try:
                    ok, info = self._enviar(event)
                except Exception as exc:  # o envio nunca derruba o backend
                    ok, info = False, f"erro inesperado ({type(exc).__name__})"
                if ok:
                    log.info("alerta %s de %s enviado: %s", event.rule, event.node_id, info)
                else:
                    log.error("alerta %s de %s NÃO enviado: %s", event.rule, event.node_id, info)
                try:
                    self._registrar(event, ok)
                except Exception:
                    log.exception("falha ao gravar o alerta %s de %s", event.rule, event.node_id)
            finally:
                self._fila.task_done()
