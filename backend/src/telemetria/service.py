"""Regras de ingestão: decide o que fazer com cada mensagem MQTT recebida.

Não conhece o paho-mqtt nem o psycopg: recebe o tópico e os bytes da mensagem
e grava por meio de um "store" (no programa, o PostgresStore; nos testes, um
falso em memória).
"""

import logging
from datetime import datetime, timedelta, timezone
from enum import Enum
from typing import Any, Callable, Protocol

from .alerts import AlertEngine, AlertEvent
from .notificador import Notificador
from .payload import PayloadError, parse_age_ms, parse_reading, parse_status, parse_topic

log = logging.getLogger(__name__)


class Store(Protocol):
    def insert_reading(
        self, time: datetime, node_id: str, stream: str, fields: dict[str, Any],
        payload: dict[str, Any],
    ) -> None: ...

    def insert_status(self, time: datetime, node_id: str, status: str) -> None: ...

    def insert_alert(self, event: AlertEvent, sent: bool) -> None: ...


class Result(Enum):
    READING_SAVED = "leitura gravada"
    STATUS_SAVED = "status gravado"
    RETAINED_STATUS_SKIPPED = "status retido ignorado"
    EMPTY_IGNORED = "mensagem vazia ignorada"
    INVALID = "mensagem inválida"
    STORE_ERROR = "erro ao gravar"


def utc_now() -> datetime:
    return datetime.now(timezone.utc)


class Ingestor:
    def __init__(self, store: Store, topic_prefix: str, clock: Callable[[], datetime] = utc_now,
                 alerts: AlertEngine | None = None, notificador: Notificador | None = None):
        self.store = store
        self.topic_prefix = topic_prefix
        self.clock = clock
        self.alerts = alerts
        self.notificador = notificador

    def _record_alerts(self, events: list[AlertEvent]) -> None:
        # Com o Notificador (ALERTAS_ENVIAR=sim), cada alerta é enviado numa
        # thread separada e gravado depois, com sent = resultado do envio. Sem
        # ele, o alerta só vai para o log e para a tabela alerts (sent = false).
        for event in events:
            if self.notificador is not None:
                log.warning("%s [enviando]", event.message)
                self.notificador.submeter(event)
                continue
            log.warning("%s [não enviado: envio desligado]", event.message)
            try:
                self.store.insert_alert(event, sent=False)
            except Exception:
                log.exception("falha ao gravar o alerta %s de %s", event.rule, event.node_id)

    def check_alerts(self) -> None:
        """Verificação periódica (nó sem enviar), chamada pelo __main__."""
        if self.alerts is not None:
            self._record_alerts(self.alerts.check_offline(self.clock()))

    def handle(self, topic: str, payload: bytes, retain: bool = False) -> Result:
        # O payload ainda não tem timestamp do dispositivo: vale o horário de
        # recebimento (ver README.md).
        received_at = self.clock()
        if not payload:
            # Payload vazio é como se apaga uma mensagem retida no broker
            # (mosquitto_pub -r -n); não é uma leitura nem um status.
            log.info("mensagem vazia em %s ignorada (limpeza de retido)", topic)
            return Result.EMPTY_IGNORED
        try:
            parsed_topic = parse_topic(topic, self.topic_prefix)
            if parsed_topic.kind == "state":
                fields, data = parse_reading(payload)
            else:
                status = parse_status(payload)
        except PayloadError as exc:
            log.warning("mensagem ignorada em %s: %s", topic, exc)
            return Result.INVALID

        node_id, stream = parsed_topic.node_id, parsed_topic.stream
        # Nome para o log: o do tópico (nó, com o sufixo do modo se houver).
        source = node_id if stream == "bruto" else f"{node_id}-{stream}"

        if parsed_topic.kind == "status" and retain:
            # Mensagem retida entregue ao (re)conectar: é o último estado
            # conhecido, não uma mudança que aconteceu agora. Gravá-la com o
            # horário atual criaria um registro falso a cada reinício do backend.
            log.info("status retido de %s: %s (não gravado)", source, status)
            return Result.RETAINED_STATUS_SKIPPED

        try:
            if parsed_topic.kind == "state":
                # Leitura feita antes do envio (SDT): volta o horário em age_ms.
                age_ms = parse_age_ms(data)
                reading_time = received_at - timedelta(milliseconds=age_ms)
                self.store.insert_reading(reading_time, node_id, stream, fields, data)
                if self.alerts is not None:
                    self._record_alerts(self.alerts.on_reading(reading_time, node_id, stream, fields))
                log.info(
                    "leitura de %s: pm1=%s pm25=%s pm10=%s hcho=%s iqar=%s voc=%s nox=%s",
                    source, fields["pm1"], fields["pm25"], fields["pm10"],
                    fields["hcho"], fields["iqar"], fields["voc_index"], fields["nox_index"],
                )
                return Result.READING_SAVED
            self.store.insert_status(received_at, node_id, status)
            log.info("status de %s: %s", source, status)
            return Result.STATUS_SAVED
        except Exception:
            log.exception("falha ao gravar mensagem de %s em %s", source, topic)
            return Result.STORE_ERROR
