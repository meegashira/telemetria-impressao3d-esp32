"""Regras de alerta sobre as leituras do nó (lógica pura, testada com pytest).

Avalia só o fluxo BRUTO de cada nó (stream = "bruto"), que tem todas as
amostras. Cada regra tem dois estados, normal e alerta, e gera um
evento só na TRANSIÇÃO: ao passar do limiar ("alerta") e ao voltar abaixo de
90 % dele ("normal"; a margem evita oscilar em torno do limiar).

Regras (os LIMIARES são PROVISÓRIOS):
  - hcho_30min: média de 30 min do formaldeído > 0,1 mg/m³ (diretriz da OMS,
    que é justamente uma média de 30 min);
  - hcho_pico:  leitura de formaldeído > 2,3 mg/m³ (valor teto da NR-15, que
    não pode ser excedido em nenhum momento);
  - pm25_5min:  média de 5 min do PM2,5 > 35 µg/m³ (padrão de 24 h da
    EPA usado como referência de curto prazo);
  - no_offline: nenhuma leitura do nó por 5 min (verificado periodicamente).

As médias só valem com pelo menos 80 % das leituras esperadas na janela (uma
a cada 10 s), para não alertar com poucas amostras (ex.: logo depois de o
backend reiniciar).

Os eventos vão para o log e para a tabela alerts e, com ALERTAS_ENVIAR=sim,
também são enviados pelo canal configurado (ver notificador.py).
"""

import threading
from collections import deque
from dataclasses import dataclass
from datetime import datetime, timedelta, timezone
from typing import Any

SAMPLE_INTERVAL_S = 10   # cadência do fluxo bruto
MIN_COVERAGE = 0.8       # fração mínima de leituras na janela para a média valer
HYSTERESIS = 0.9         # volta ao normal abaixo de 90 % do limiar
STALE_S = 300            # 5 min: nó sem enviar

# Horário de Brasília nas mensagens (sem horário de verão desde 2019).
BRT = timezone(timedelta(hours=-3), "BRT")


@dataclass(frozen=True)
class Rule:
    id: str
    field: str            # campo da leitura (hcho, pm25)
    window_s: int         # 0 = leitura atual; > 0 = média da janela
    threshold: float      # PROVISÓRIO
    label: str            # como aparece na mensagem
    unit: str
    reference: str
    decimals: int


RULES: tuple[Rule, ...] = (
    Rule("hcho_30min", "hcho", 1800, 0.1, "HCHO (média 30 min)", "mg/m³", "diretriz da OMS", 3),
    Rule("hcho_pico", "hcho", 0, 2.3, "HCHO", "mg/m³", "valor teto da NR-15", 3),
    Rule("pm25_5min", "pm25", 300, 35.0, "PM2,5 (média 5 min)", "µg/m³", "referência de curto prazo do plano", 1),
)


@dataclass(frozen=True)
class AlertEvent:
    time: datetime
    node_id: str | None        # None nos envios de teste
    rule: str
    state: str                 # "alerta" ou "normal"
    value: float | None
    threshold: float | None
    message: str


def _fmt(value: float, decimals: int) -> str:
    return f"{value:.{decimals}f}".replace(".", ",")


def _clock(t: datetime) -> str:
    return t.astimezone(BRT).strftime("%d/%m %H:%M")


class _DeviceState:
    def __init__(self) -> None:
        self.samples: deque[tuple[datetime, dict[str, Any]]] = deque()
        self.active: set[str] = set()
        self.last_seen: datetime | None = None


class AlertEngine:
    """Guarda as últimas leituras de cada nó e decide os eventos de alerta.

    Usado por duas threads (mensagens do MQTT e verificação periódica de nó
    offline), por isso os métodos públicos tomam um lock.
    """

    def __init__(self, rules: tuple[Rule, ...] = RULES):
        self.rules = rules
        self.max_window_s = max([r.window_s for r in rules] + [STALE_S])
        self._devices: dict[str, _DeviceState] = {}
        self._lock = threading.Lock()

    def on_reading(self, time: datetime, node_id: str, stream: str,
                   fields: dict[str, Any]) -> list[AlertEvent]:
        if stream != "bruto":
            return []
        with self._lock:
            st = self._devices.setdefault(node_id, _DeviceState())
            events: list[AlertEvent] = []

            if "no_offline" in st.active:
                st.active.discard("no_offline")
                events.append(AlertEvent(time, node_id, "no_offline", "normal", None, None,
                                         f"Normalizado {node_id}: o nó voltou a enviar leituras. {_clock(time)}"))
            st.last_seen = time

            st.samples.append((time, fields))
            while st.samples and (time - st.samples[0][0]).total_seconds() > self.max_window_s:
                st.samples.popleft()

            for rule in self.rules:
                value = self._value(st, rule, time)
                if value is None:
                    continue
                events.extend(self._transition(st, rule, value, time, node_id))

            return events

    def check_offline(self, now: datetime) -> list[AlertEvent]:
        events: list[AlertEvent] = []
        with self._lock:
            for node_id, st in self._devices.items():
                if st.last_seen is None or "no_offline" in st.active:
                    continue
                if (now - st.last_seen).total_seconds() >= STALE_S:
                    st.active.add("no_offline")
                    events.append(AlertEvent(
                        now, node_id, "no_offline", "alerta", None, None,
                        f"ALERTA {node_id}: nenhuma leitura desde {_clock(st.last_seen)} "
                        f"(nó desligado, sem Wi-Fi ou broker fora do ar)."))
        return events

    def _value(self, st: _DeviceState, rule: Rule, now: datetime) -> float | None:
        if rule.window_s == 0:
            v = st.samples[-1][1].get(rule.field)
            return float(v) if v is not None else None
        values = [f[rule.field] for t, f in st.samples
                  if (now - t).total_seconds() < rule.window_s and f.get(rule.field) is not None]
        if len(values) < MIN_COVERAGE * rule.window_s / SAMPLE_INTERVAL_S:
            return None
        return sum(values) / len(values)

    def _transition(self, st: _DeviceState, rule: Rule, value: float, time: datetime,
                    node_id: str) -> list[AlertEvent]:
        shown = f"{_fmt(value, rule.decimals)} {rule.unit}"
        limit = f"{rule.threshold:g} {rule.unit}".replace(".", ",")  # como na norma: 0,1 / 2,3 / 35
        if rule.id not in st.active and value > rule.threshold:
            st.active.add(rule.id)
            return [AlertEvent(time, node_id, rule.id, "alerta", value, rule.threshold,
                               f"ALERTA {node_id}: {rule.label} = {shown}, acima de {limit} "
                               f"({rule.reference}). {_clock(time)}")]
        if rule.id in st.active and value < rule.threshold * HYSTERESIS:
            st.active.discard(rule.id)
            return [AlertEvent(time, node_id, rule.id, "normal", value, rule.threshold,
                               f"Normalizado {node_id}: {rule.label} = {shown} "
                               f"(limite {limit}). {_clock(time)}")]
        return []
