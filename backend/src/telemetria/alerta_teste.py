"""Envia UMA mensagem de teste pelo canal de alerta, para conferir se chega.

Rodado à mão (nunca automaticamente):

    docker compose exec backend python -m telemetria.alerta_teste

Canal em ALERTAS_CANAL (.env): "email" (padrão e único; SMTP_* e
ALERTA_EMAIL_PARA). O
resultado também fica na tabela alerts (regra "teste"), se o banco estiver
acessível.
"""

import os
import sys
from datetime import datetime, timezone

from . import email_alerta
from .alerts import BRT, AlertEvent


def main() -> int:
    canal = os.environ.get("ALERTAS_CANAL", "email").strip().lower() or "email"
    now = datetime.now(timezone.utc)
    text = (f"Teste do sistema de telemetria (TCC) às {now.astimezone(BRT).strftime('%d/%m %H:%M')}: "
            f"se esta mensagem chegou, o envio de alertas por {canal} funciona.")

    if canal == "email":
        cfg = email_alerta.SmtpConfig.from_env(dict(os.environ))
        if cfg is None:
            print("Defina SMTP_HOST, SMTP_USER, SMTP_PASSWORD e ALERTA_EMAIL_PARA no .env e "
                  "recrie o backend (docker compose up -d backend).", file=sys.stderr)
            return 2
        ok, info = email_alerta.send(cfg, "[Telemetria] Teste de alerta", text)
    else:
        print(f"ALERTAS_CANAL desconhecido: {canal!r} (use email)", file=sys.stderr)
        return 2

    print(("Enviada: " if ok else "FALHOU: ") + info)

    database_url = os.environ.get("DATABASE_URL")
    if database_url:
        try:
            from .storage import PostgresStore
            PostgresStore(database_url).insert_alert(
                AlertEvent(now, None, "teste", "teste", None, None, f"[{canal}] {text}"), sent=ok)
        except Exception as exc:  # o teste do envio vale mesmo sem o registro
            print(f"(não registrei na tabela alerts: {type(exc).__name__})", file=sys.stderr)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
