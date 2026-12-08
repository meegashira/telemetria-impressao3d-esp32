"""Envio de alertas por e-mail (SMTP), só biblioteca padrão.

Canal de envio dos alertas. Usado pelo envio
automático dos alertas (notificador.py, com ALERTAS_ENVIAR=sim) e pelo envio
de TESTE (python -m telemetria.alerta_teste), rodado à mão.

Configuração (variáveis de ambiente, vindas do .env):
  SMTP_HOST, SMTP_PORT  ex.: smtp.gmail.com e 587 (STARTTLS) ou 465 (SSL)
  SMTP_USER             conta que envia (também é o remetente)
  SMTP_PASSWORD         no Gmail, uma "senha de app" (não a senha da conta)
  ALERTA_EMAIL_PARA     destinatário(s), separados por vírgula

A senha nunca vai para o log: as mensagens de erro mostram só o tipo do erro.
"""

import smtplib
import ssl
from dataclasses import dataclass
from email.message import EmailMessage


@dataclass(frozen=True)
class SmtpConfig:
    host: str
    port: int
    user: str
    password: str
    to: tuple[str, ...]

    @staticmethod
    def from_env(env: dict[str, str]) -> "SmtpConfig | None":
        host = env.get("SMTP_HOST", "").strip()
        user = env.get("SMTP_USER", "").strip()
        password = env.get("SMTP_PASSWORD", "").strip()
        to = tuple(a.strip() for a in env.get("ALERTA_EMAIL_PARA", "").split(",") if a.strip())
        if not (host and user and password and to):
            return None
        return SmtpConfig(host, int(env.get("SMTP_PORT", "587") or 587), user, password, to)


def build_message(cfg: SmtpConfig, subject: str, body: str) -> EmailMessage:
    msg = EmailMessage()
    msg["From"] = cfg.user
    msg["To"] = ", ".join(cfg.to)
    msg["Subject"] = subject
    msg.set_content(body)
    return msg


def send(cfg: SmtpConfig, subject: str, body: str, timeout_s: float = 20) -> tuple[bool, str]:
    """Envia o e-mail. Retorna (sucesso, descrição sem a senha)."""
    msg = build_message(cfg, subject, body)
    context = ssl.create_default_context()
    try:
        if cfg.port == 465:
            server = smtplib.SMTP_SSL(cfg.host, cfg.port, timeout=timeout_s, context=context)
        else:
            server = smtplib.SMTP(cfg.host, cfg.port, timeout=timeout_s)
        with server:
            if cfg.port != 465:
                server.starttls(context=context)
            server.login(cfg.user, cfg.password)
            server.send_message(msg)
        return True, f"enviado para {', '.join(cfg.to)}"
    except smtplib.SMTPAuthenticationError:
        return False, "login recusado (no Gmail, use uma senha de app)"
    except (smtplib.SMTPException, OSError) as exc:
        return False, f"falha no envio ({type(exc).__name__})"
