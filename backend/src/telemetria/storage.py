"""Gravação no PostgreSQL/TimescaleDB (esquema em src/db/migrations)."""

import logging
from datetime import datetime
from typing import Any

import psycopg
from psycopg.types.json import Jsonb

from .alerts import AlertEvent
from .payload import READING_FIELDS

log = logging.getLogger(__name__)

_READING_COLUMNS = ["time", "node_id", "stream", *READING_FIELDS.keys(), "payload"]
_INSERT_READING = (
    f"INSERT INTO readings ({', '.join(_READING_COLUMNS)}) "
    f"VALUES ({', '.join(['%s'] * len(_READING_COLUMNS))})"
)
_INSERT_STATUS = "INSERT INTO device_status (time, node_id, status) VALUES (%s, %s, %s)"
_INSERT_ALERT = (
    "INSERT INTO alerts (time, node_id, rule, state, value, threshold, message, sent) "
    "VALUES (%s, %s, %s, %s, %s, %s, %s, %s)"
)
# Cadastro automático do nó na primeira mensagem (as leituras têm chave
# estrangeira para sensor_node; sem isso, um nó novo seria recusado).
_INSERT_NODE = (
    "INSERT INTO sensor_node (node_id, first_seen) VALUES (%s, %s) ON CONFLICT (node_id) DO NOTHING"
)


class PostgresStore:
    """Uma conexão em autocommit, refeita automaticamente se cair."""

    def __init__(self, database_url: str):
        self.database_url = database_url
        self._conn: psycopg.Connection | None = None
        self._known_nodes: set[str] = set()  # já cadastrados nesta execução

    def _connection(self) -> psycopg.Connection:
        if self._conn is None or self._conn.closed:
            self._conn = psycopg.connect(self.database_url, autocommit=True)
            log.info("conectado ao banco")
        return self._conn

    def _execute(self, sql: str, params: list[Any]) -> None:
        # Uma nova tentativa se a conexão tiver caído (ex.: banco reiniciado).
        try:
            self._connection().execute(sql, params)
        except psycopg.OperationalError:
            log.warning("conexão com o banco perdida; reconectando")
            self._conn = None
            self._connection().execute(sql, params)

    def _ensure_node(self, node_id: str, time: datetime) -> None:
        if node_id not in self._known_nodes:
            self._execute(_INSERT_NODE, [node_id, time])
            self._known_nodes.add(node_id)

    def insert_reading(
        self, time: datetime, node_id: str, stream: str, fields: dict[str, Any],
        payload: dict[str, Any],
    ) -> None:
        self._ensure_node(node_id, time)
        values = [time, node_id, stream, *(fields[name] for name in READING_FIELDS), Jsonb(payload)]
        self._execute(_INSERT_READING, values)

    def insert_status(self, time: datetime, node_id: str, status: str) -> None:
        self._ensure_node(node_id, time)
        self._execute(_INSERT_STATUS, [time, node_id, status])

    def insert_alert(self, event: AlertEvent, sent: bool) -> None:
        self._execute(_INSERT_ALERT, [event.time, event.node_id, event.rule, event.state,
                                      event.value, event.threshold, event.message, sent])
