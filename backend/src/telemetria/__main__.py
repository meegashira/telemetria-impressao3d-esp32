"""Ponto de entrada: python -m telemetria.

Assina <prefixo>/+/state e <prefixo>/+/status no broker e entrega cada mensagem
ao Ingestor, que valida e grava no banco.
"""

import logging
import os
import logging.handlers
import signal
import threading
import time

import paho.mqtt.client as mqtt

from .alerts import AlertEngine
from .config import load_config
from .notificador import Notificador, criar_envio
from .service import Ingestor
from .storage import PostgresStore

log = logging.getLogger("telemetria")

# Rotação do arquivo de log: até 5 arquivos antigos de 10 MB cada.
LOG_FILE_MAX_BYTES = 10 * 1024 * 1024
LOG_FILE_BACKUPS = 5


def setup_logging(level: str, log_file: str | None) -> None:
    """Log na saída padrão (docker logs) e, se configurado, também em arquivo.

    Os horários são em UTC, no formato ISO 8601 com o sufixo Z, iguais aos
    gravados no banco.
    """
    formatter = logging.Formatter(
        "%(asctime)s.%(msecs)03dZ %(levelname)s %(name)s: %(message)s",
        datefmt="%Y-%m-%dT%H:%M:%S",
    )
    formatter.converter = time.gmtime

    handlers: list[logging.Handler] = [logging.StreamHandler()]
    if log_file:
        handlers.append(
            logging.handlers.RotatingFileHandler(
                log_file, maxBytes=LOG_FILE_MAX_BYTES, backupCount=LOG_FILE_BACKUPS,
                encoding="utf-8",
            )
        )
    for handler in handlers:
        handler.setFormatter(formatter)
    logging.basicConfig(level=level, handlers=handlers)
    if log_file:
        log.info("log também em arquivo: %s", log_file)


def main() -> None:
    config = load_config()
    setup_logging(config.log_level, config.log_file)

    store = PostgresStore(config.database_url)
    enviar = criar_envio(dict(os.environ))
    notificador = Notificador(enviar, store.insert_alert) if enviar else None
    log.info("envio de alertas: %s", "ligado" if notificador else "desligado (só registro)")
    ingestor = Ingestor(store, config.topic_prefix, alerts=AlertEngine(), notificador=notificador)
    topics = [(f"{config.topic_prefix}/+/state", 1), (f"{config.topic_prefix}/+/status", 1)]

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=config.mqtt_client_id)
    client.username_pw_set(config.mqtt_user, config.mqtt_password)
    client.reconnect_delay_set(min_delay=1, max_delay=30)

    def on_connect(client, userdata, flags, reason_code, properties):
        if reason_code.is_failure:
            log.error("broker recusou a conexão: %s", reason_code)
            return
        log.info("conectado ao broker %s:%s", config.mqtt_host, config.mqtt_port)
        # Assina de novo a cada conexão (a sessão não é persistente).
        client.subscribe(topics)
        log.info("assinando %s", ", ".join(t for t, _ in topics))

    def on_disconnect(client, userdata, flags, reason_code, properties):
        log.warning("desconectado do broker (%s); tentando reconectar", reason_code)

    def on_message(client, userdata, msg):
        ingestor.handle(msg.topic, msg.payload, retain=msg.retain)

    client.on_connect = on_connect
    client.on_disconnect = on_disconnect
    client.on_message = on_message

    def stop(signum, frame):
        log.info("encerrando")
        parar.set()
        client.disconnect()

    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)

    # Verificação periódica dos alertas que dependem do tempo, e não de uma
    # mensagem (nó que parou de enviar).
    parar = threading.Event()

    def verificar_alertas():
        while not parar.wait(60):
            try:
                ingestor.check_alerts()
            except Exception:
                log.exception("falha na verificação periódica de alertas")

    threading.Thread(target=verificar_alertas, name="alertas", daemon=True).start()

    client.connect_async(config.mqtt_host, config.mqtt_port, keepalive=30)
    client.loop_forever(retry_first_connection=True)


if __name__ == "__main__":
    main()
