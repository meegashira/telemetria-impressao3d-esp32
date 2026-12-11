#!/usr/bin/env python3
# Gera dashboards/telemetria.json (dashboard "Telemetria (nó sensor)").
#
# O JSON é a fonte que o Grafana carrega (provisionado, sem salvar pela
# interface); este script é o jeito de editá-lo. Altere aqui e rode:
#   python3 grafana/tools/gerar_telemetria.py
# O Grafana relê a pasta dashboards/ sozinho em alguns segundos.
# Saída padrão: ../dashboards/telemetria.json (ou o caminho passado como argumento).
import json, os, sys

DS = {"type": "grafana-postgresql-datasource", "uid": "timescaledb"}
# Paleta categórica validada (passos para o tema escuro do Grafana), em ordem fixa.
S1, S2, S3 = "#3987e5", "#d95926", "#199e70"
UG = "suffix: µg/m³"
# Seletores no topo: $node (nó) e $modo (modo de envio: bruto, deadband ou sdt).
WHERE = "WHERE $__timeFilter(time) AND node_id = '$node' AND stream = '$modo'"

panels = []
pid = [0]
def nid():
    pid[0] += 1
    return pid[0]

def target(sql, fmt="time_series", ref="A"):
    return {"refId": ref, "datasource": DS, "editorMode": "code", "format": fmt,
            "rawQuery": True, "rawSql": sql}

def override(name, color):
    return {"matcher": {"id": "byName", "options": name},
            "properties": [{"id": "color", "value": {"mode": "fixed", "fixedColor": color}}]}

def row(title, y):
    panels.append({"type": "row", "title": title, "id": nid(), "collapsed": False,
                   "gridPos": {"h": 1, "w": 24, "x": 0, "y": y}, "panels": []})

# Lacuna máxima ligada pela linha: heartbeat de 10 min dos modos de borda, mais
# o arredondamento do intervalo do gráfico (o time_bucket afasta dois pontos em
# até 1 intervalo: 2 min no período de 24 h, 5 min no de 2 dias) e o atraso da
# rede. Com 11 min, os heartbeats de 10 min 10 s viravam 11 a 12 min e a linha
# de deadband/SDT quebrava com o ar estável.
SPAN_NULLS_MS = 15 * 60 * 1000

# O deadband é desenhado em degraus: o receptor mantém o último valor recebido até
# o próximo envio (é assim que as métricas de fidelidade o reconstroem). O estilo
# da linha não pode depender de $modo, então os painéis que filtram pelo modo têm
# duas consultas iguais com guardas opostas: A (bruto e SDT, linha reta entre os
# pontos) e D (só deadband, "stepAfter"; B já é usada pela linha da OMS no HCHO). Só uma devolve dados por vez; nomes e
# cores das séries não mudam.
SO_DEADBAND = WHERE + " AND '$modo' = 'deadband'"
SEM_DEADBAND = WHERE + " AND '$modo' <> 'deadband'"
DEGRAUS = {"matcher": {"id": "byFrameRefID", "options": "D"},
           "properties": [{"id": "custom.lineInterpolation", "value": "stepAfter"}]}

def timeseries(title, sql, x, y, w, h, unit, series, description="", decimals=None,
               thresholds=None, draw="line", min_=None, interp="linear", soft_max=None):
    custom = {"drawStyle": draw, "lineWidth": 2, "fillOpacity": 0 if draw == "line" else 80,
              "showPoints": "never", "spanNulls": SPAN_NULLS_MS, "axisBorderShow": False,
              "gradientMode": "none", "lineInterpolation": interp}
    defaults = {"unit": unit, "custom": custom,
                "color": {"mode": "fixed", "fixedColor": S1}}
    if decimals is not None: defaults["decimals"] = decimals
    if min_ is not None: defaults["min"] = min_
    if soft_max is not None: custom["axisSoftMax"] = soft_max
    if thresholds:
        defaults["thresholds"] = {"mode": "absolute", "steps": thresholds}
        custom["thresholdsStyle"] = {"mode": "dashed"}
    targets, overrides = [target(sql)], [override(n, c) for n, c in series]
    if WHERE in sql:  # painel que segue o modo escolhido: deadband em degraus
        targets = [target(sql.replace(WHERE, SEM_DEADBAND), ref="A"),
                   target(sql.replace(WHERE, SO_DEADBAND), ref="D")]
        overrides.append(DEGRAUS)
    p = {"type": "timeseries", "title": title, "id": nid(), "datasource": DS,
         "description": description, "interval": "10s",
         "gridPos": {"h": h, "w": w, "x": x, "y": y},
         "targets": targets,
         "fieldConfig": {"defaults": defaults, "overrides": overrides},
         "options": {"legend": {"displayMode": "list", "placement": "bottom",
                                "showLegend": len(series) >= 2},
                     "tooltip": {"mode": "multi", "sort": "none"}}}
    panels.append(p)

def stat(title, sql, x, y, w, unit=None, decimals=None, thresholds=None, mappings=None,
         color_mode="none", fields="", text_mode="value", description="", fmt="table"):
    defaults = {"color": {"mode": "thresholds"},
                "thresholds": {"mode": "absolute",
                               "steps": thresholds or [{"color": "text", "value": None}]}}
    if unit: defaults["unit"] = unit
    if decimals is not None: defaults["decimals"] = decimals
    # null = PMS sem leitura recente (o firmware publica null em vez de repetir
    # a última leitura).
    defaults["mappings"] = (mappings or []) + [
        {"type": "special", "options": {"match": "null", "result": {"text": "Sem leitura", "index": 99}}}]
    panels.append({"type": "stat", "title": title, "id": nid(), "datasource": DS,
                   "description": description,
                   "gridPos": {"h": 4, "w": w, "x": x, "y": y},
                   "targets": [target(sql, fmt)],
                   "fieldConfig": {"defaults": defaults, "overrides": []},
                   "options": {"reduceOptions": {"calcs": ["lastNotNull"], "fields": fields, "values": False},
                               "colorMode": color_mode, "graphMode": "none", "textMode": text_mode,
                               "justifyMode": "center", "orientation": "auto"}})

NR15 = ("Valor teto da NR-15 (Anexo 11, limite de tolerância ocupacional): 2,3 mg/m³ (1,6 ppm), que não pode "
        "ser excedido em nenhum momento da jornada. A faixa efetiva do PMS5003ST vai só até 1 mg/m³: leituras perto "
        "desse limite estão fora da faixa medida com confiança.")
OMS = ("Diretriz da OMS para ar interno (WHO guidelines for indoor air quality, 2010): 0,1 mg/m³ como média de "
       "qualquer período de 30 minutos.")
# A saúde da conexão é a do nó físico, então esses painéis usam sempre o fluxo
# bruto do nó (os modos de borda ficam minutos sem enviar de propósito).
NODE = "node_id = '$node'"
RAW = "node_id = '$node' AND stream = 'bruto'"
LAST = "FROM readings WHERE node_id = '$node' AND stream = '$modo' ORDER BY time DESC LIMIT 1"

# --- Agora -----------------------------------------------------------------
row("Agora", 0)
stat("Conexão",
     "SELECT status FROM device_status WHERE " + NODE + " ORDER BY time DESC LIMIT 1",
     0, 1, 4, fields="/^status$/", color_mode="background",
     mappings=[{"type": "value", "options": {
         "online": {"text": "Online", "color": "green", "index": 0},
         "offline": {"text": "Offline", "color": "red", "index": 1}}}],
     description="Último status publicado pelo nó (online ao conectar; offline pelo LWT do broker quando a conexão cai). "
                 "Nos modos deadband e SDT, mostra o do nó físico (fluxo bruto).")
stat("Última leitura há",
     "SELECT EXTRACT(EPOCH FROM now() - max(time)) AS idade FROM readings WHERE " + RAW,
     4, 1, 4, unit="s", decimals=0, color_mode="background",
     thresholds=[{"color": "green", "value": None}, {"color": "orange", "value": 30},
                 {"color": "red", "value": 120}],
     description="Tempo desde a última leitura do fluxo bruto (a cada 10 s; acima de 30 s, leituras estão faltando). "
                 "Nos modos deadband e SDT também mostra o fluxo bruto do mesmo nó, porque esses modos ficam "
                 "minutos sem enviar de propósito.")
stat("IQAr (indicativo)",
     "SELECT iqar AS \"IQAr\", CASE WHEN iqar IS NULL THEN 'Sem leitura do PMS' WHEN iqar <= 40 THEN 'N1 - Boa' WHEN iqar <= 80 THEN 'N2 - Moderada' "
     "WHEN iqar <= 120 THEN 'N3 - Ruim' WHEN iqar <= 200 THEN 'N4 - Muito Ruim' ELSE 'N5 - Péssima' END AS \"Classe\" " + LAST,
     8, 1, 4, fields="/^IQAr$/", color_mode="background", text_mode="value",
     thresholds=[{"color": "green", "value": None}, {"color": "yellow", "value": 41},
                 {"color": "orange", "value": 81}, {"color": "red", "value": 121},
                 {"color": "purple", "value": 201}],
     description="IQAr (CONAMA 506/2024) calculado pelo firmware sobre a leitura instantânea de MP2,5 e MP10. "
                 "O índice oficial usa médias de 24 h: este valor é só indicativo. "
                 "Faixas: 0-40 Boa, 41-80 Moderada, 81-120 Ruim, 121-200 Muito Ruim, >200 Péssima.")
stat("Classe IQAr",
     "SELECT CASE WHEN iqar IS NULL THEN 'Sem leitura do PMS' WHEN iqar <= 40 THEN 'N1 - Boa' WHEN iqar <= 80 THEN 'N2 - Moderada' "
     "WHEN iqar <= 120 THEN 'N3 - Ruim' WHEN iqar <= 200 THEN 'N4 - Muito Ruim' ELSE 'N5 - Péssima' END AS classe " + LAST,
     12, 1, 4, fields="/^classe$/",
     description="Classe do IQAr indicativo (ver painel ao lado).")
stat("PM2,5", "SELECT pm25 " + LAST, 16, 1, 4, unit=UG, decimals=0,
     description="Última leitura de MP2,5 (condição atmosférica).")
stat("HCHO", "SELECT hcho " + LAST, 20, 1, 4, unit="suffix: mg/m³", decimals=3,
     color_mode="value",
     thresholds=[{"color": "text", "value": None}, {"color": "orange", "value": 0.1},
                 {"color": "red", "value": 2.3}],
     description="Última leitura de formaldeído do PMS5003ST. Laranja a partir de 0,1 mg/m³ e vermelho a partir "
                 "de 2,3 mg/m³. " + OMS + " Aqui ela é comparada a uma leitura instantânea, só como alerta. " + NR15)

# --- Material particulado e índice ------------------------------------------
row("Partículas", 5)
timeseries("Material particulado",
    "SELECT $__timeGroupAlias(time, $__interval, NULL), avg(pm1) AS \"PM1,0\", avg(pm25) AS \"PM2,5\", avg(pm10) AS \"PM10\"\n"
    f"FROM readings {WHERE}\nGROUP BY 1 ORDER BY 1",
    0, 6, 12, 9, UG, [("PM1,0", S1), ("PM2,5", S2), ("PM10", S3)], decimals=0, min_=0,
    description="Concentração mássica em condição atmosférica, média por intervalo do gráfico. "
                "O sensor mede partículas a partir de 0,3 µm (não conta partículas ultrafinas).")
timeseries("IQAr (indicativo)",
    "SELECT $__timeGroupAlias(time, $__interval, NULL), avg(iqar) AS \"IQAr\"\n"
    f"FROM readings {WHERE}\nGROUP BY 1 ORDER BY 1",
    12, 6, 12, 9, "none", [("IQAr", S1)], decimals=0, min_=0,
    thresholds=[{"color": "transparent", "value": None}, {"color": "#8c8c8c", "value": 40},
                {"color": "#8c8c8c", "value": 80}, {"color": "#8c8c8c", "value": 120},
                {"color": "#8c8c8c", "value": 200}],
    description="IQAr instantâneo calculado pelo firmware. Linhas tracejadas: limites das classes "
                "(40 Boa | 80 Moderada | 120 Ruim | 200 Muito Ruim). O oficial usa médias de 24 h.")
# O PMS entrega a contagem por 0,1 L (100 cm³); o painel mostra por cm³, a
# unidade usual nos estudos de emissão de impressoras 3D. O banco guarda o
# valor do sensor (count_03um, por 0,1 L), sem conversão.
timeseries("Número de partículas > 0,3 µm",
    "SELECT $__timeGroupAlias(time, $__interval, NULL), avg(count_03um) / 100.0 AS \"> 0,3 µm\"\n"
    f"FROM readings {WHERE}\nGROUP BY 1 ORDER BY 1",
    0, 15, 24, 7, "suffix: partículas/cm³", [("> 0,3 µm", S1)], decimals=1, min_=0,
    description="Concentração em NÚMERO (contagem), não em massa: quantas partículas com diâmetro acima de "
                "0,3 µm há em cada cm³ de ar. Não é comparável aos µg/m³ do gráfico de material particulado "
                "(converter exigiria a distribuição de tamanhos e a densidade das partículas). Reage antes às "
                "partículas pequenas, típicas da impressão FDM. O sensor entrega a contagem por 0,1 L "
                "(100 cm³); o valor é dividido por 100.")

# --- Gases --------------------------------------------------------------------
row("Gases", 22)
OMS_SERIE = "OMS: 0,1 mg/m³ (média de 30 min)"
timeseries("Formaldeído (HCHO) · NR-15: 2,3 mg/m³",
    "SELECT $__timeGroupAlias(time, $__interval, NULL), avg(hcho) AS \"HCHO\"\n"
    f"FROM readings {WHERE}\nGROUP BY 1 ORDER BY 1",
    0, 23, 8, 9, "suffix: mg/m³", [("HCHO", S1), (OMS_SERIE, "orange")], decimals=3, min_=0, soft_max=0.12,
    thresholds=[{"color": "transparent", "value": None}, {"color": "red", "value": 2.3}],
    description="Sonda eletroquímica do PMS5003ST (resolução 0,01 mg/m³). Linha tracejada laranja (na legenda): "
                + OMS + " O gráfico mostra médias por intervalo, não necessariamente de 30 min: um trecho acima da "
                "linha pede atenção, mas não comprova violação da diretriz. Valor teto da NR-15 (no título; linha "
                "tracejada vermelha): " + NR15 + " O eixo vai sempre até pelo menos 0,12 mg/m³, para a linha da OMS "
                "ficar visível, mas não é esticado até 2,3 mg/m³, para não achatar as leituras: a linha vermelha só "
                "aparece quando os valores se aproximam dela.")
# Linha de referência da OMS como série (para aparecer na legenda): dois
# pontos, do início ao fim do intervalo do gráfico, tracejada e mais fina.
panels[-1]["targets"].append(target(
    f"SELECT $__timeFrom()::timestamptz AS time, 0.1 AS \"{OMS_SERIE}\"\n"
    f"UNION ALL SELECT $__timeTo()::timestamptz, 0.1", ref="B"))
panels[-1]["fieldConfig"]["overrides"][1]["properties"] += [
    {"id": "custom.lineStyle", "value": {"fill": "dash", "dash": [10, 10]}},
    {"id": "custom.lineWidth", "value": 1}]
timeseries("Índice de VOC (SGP41)",
    "SELECT $__timeGroupAlias(time, $__interval, NULL), avg(voc_index) AS \"VOC\"\n"
    f"FROM readings {WHERE}\nGROUP BY 1 ORDER BY 1",
    8, 23, 8, 9, "none", [("VOC", S1)], decimals=0, min_=0,
    thresholds=[{"color": "transparent", "value": None}, {"color": "#8c8c8c", "value": 100}],
    description="Índice de VOC do Sensirion Gas Index Algorithm (1 a 500). 100 (linha tracejada) = média "
                "recente do ambiente; acima disso, mais VOC que o normal. Índice agregado: não identifica "
                "compostos (ex.: estireno). Depois de cada reinício do ESP32 o algoritmo reaprende a "
                "referência: as primeiras horas não são confiáveis.")
timeseries("Índice de NOx (SGP41)",
    "SELECT $__timeGroupAlias(time, $__interval, NULL), avg(nox_index) AS \"NOx\"\n"
    f"FROM readings {WHERE}\nGROUP BY 1 ORDER BY 1",
    16, 23, 8, 9, "none", [("NOx", S1)], decimals=0, min_=0,
    description="Índice de NOx do Sensirion Gas Index Algorithm (1 a 500). 1 = ar limpo; sobe com gases "
                "oxidantes, típicos de combustão. Pouco relacionado à impressão FDM normal. Leva mais tempo "
                "que o VOC para estabilizar depois de cada reinício do ESP32.")

# --- Ambiente -----------------------------------------------------------------
row("Ambiente", 32)
# O Grafana não tem passo fixo no eixo Y. Para ele não dar zoom em variações de
# 0,1 °C (resolução do PMS), duas séries invisíveis (escala_min/escala_max)
# obrigam o eixo a cobrir pelo menos 3 °C em volta dos dados, com extremos em
# múltiplos de 0,5 °C; nessa faixa as marcas tendem a ficar de 0,5 em 0,5 °C.
timeseries("Temperatura",
    "WITH f AS (SELECT min(temperature) AS mn, max(temperature) AS mx\n"
    f"           FROM readings {WHERE}),\n"
    "     e AS (SELECT floor(((mn + mx) / 2 - greatest(1.5, (mx - mn) / 2)) * 2) / 2 AS lo,\n"
    "                  ceil(((mn + mx) / 2 + greatest(1.5, (mx - mn) / 2)) * 2) / 2 AS hi FROM f)\n"
    "SELECT $__timeGroupAlias(time, $__interval, NULL), avg(temperature) AS \"Temperatura\",\n"
    "       min(e.lo) AS escala_min, min(e.hi) AS escala_max\n"
    f"FROM readings CROSS JOIN e {WHERE}\nGROUP BY 1 ORDER BY 1",
    0, 33, 12, 7, "celsius", [("Temperatura", S1)], decimals=1,
    description="Sensor interno do PMS5003ST; também usado para compensar o SGP41. "
                "O eixo mostra pelo menos 3 °C, para variações de 0,1 °C não parecerem saltos.")
# Séries de escala: entram no cálculo do eixo, mas não aparecem.
for p_ in panels[-1:]:
    p_["fieldConfig"]["overrides"].append(
        {"matcher": {"id": "byRegexp", "options": "^escala_(min|max)$"},
         "properties": [{"id": "custom.lineWidth", "value": 0},
                        {"id": "color", "value": {"mode": "fixed", "fixedColor": "transparent"}},
                        {"id": "custom.hideFrom", "value": {"legend": True, "tooltip": True, "viz": False}}]})
timeseries("Umidade relativa",
    "SELECT $__timeGroupAlias(time, $__interval, NULL), avg(humidity) AS \"Umidade\"\n"
    f"FROM readings {WHERE}\nGROUP BY 1 ORDER BY 1",
    12, 33, 12, 7, "percent", [("Umidade", S1)], decimals=1, min_=0,
    description="Sensor interno do PMS5003ST; também usado para compensar o SGP41. Eixo fixo de 0 a 100 %.")
panels[-1]["fieldConfig"]["defaults"]["max"] = 100

# --- Conexão ------------------------------------------------------------------
row("Conexão", 40)
# Recebimento no período: leituras recebidas / esperadas (1 a cada 10 s). O
# período começa na primeira leitura do dispositivo (se for depois do início do
# intervalo do gráfico) e termina em "agora" (se o intervalo for no futuro).
RECEB_SQL = """WITH periodo AS (
  SELECT greatest($__timeFrom(), (SELECT min(time) FROM readings WHERE RAW_ID)) AS ini,
         least($__timeTo(), now()) AS fim
), contagem AS (
  SELECT count(*) AS recebidas FROM readings WHERE $__timeFilter(time) AND RAW_ID
), esperado AS (
  -- uma leitura a cada 10 s, contando a do início e a do fim do período
  SELECT floor(extract(epoch FROM fim - ini) / 10)::bigint + 1 AS esperadas FROM periodo
)
SELECT least(100.0, 100.0 * recebidas / esperadas) AS "Recebido",
       recebidas || ' de ' || esperadas || ' esperadas' AS "Leituras"
FROM contagem, esperado""".replace("RAW_ID", RAW)
stat("Recebimento no período", RECEB_SQL, 0, 41, 4, unit="percent", decimals=1,
     color_mode="value", fields="/.*/", text_mode="value",
     thresholds=[{"color": "red", "value": None}, {"color": "orange", "value": 90},
                 {"color": "green", "value": 98}],
     description="Leituras gravadas no período do gráfico sobre as esperadas (uma a cada 10 s), contando a partir "
                 "da primeira leitura do dispositivo. Verde >= 98 %, laranja >= 90 %, vermelho abaixo disso. "
                 "Firmwares anteriores ao ajuste de cadência publicavam a cada ~10,02 s e ficam um pouco abaixo de 100 %. "
                 "Nos modos deadband e SDT, mostra o fluxo bruto do mesmo nó (saúde da conexão).")
panels[-1]["gridPos"]["h"] = 5
panels[-1]["fieldConfig"]["overrides"] = [{"matcher": {"id": "byName", "options": "Leituras"},
    "properties": [{"id": "color", "value": {"mode": "fixed", "fixedColor": "text"}}]}]

# Mensagens enviadas pelo modo selecionado e quanto isso é do envio bruto.
stat("Mensagens no período",
     "SELECT count(*) FILTER (WHERE stream = '$modo') AS \"Mensagens\",\n"
     "       100.0 * count(*) FILTER (WHERE stream = '$modo')\n"
     "         / nullif(count(*) FILTER (WHERE stream = 'bruto'), 0) AS \"do bruto\"\n"
     "FROM readings WHERE $__timeFilter(time) AND " + NODE + " AND stream IN ('$modo', 'bruto')",
     4, 41, 4, decimals=0, fields="/.*/",
     description="Mensagens gravadas no período para o dispositivo selecionado e quanto isso representa do envio "
                 "periódico bruto do mesmo nó no mesmo período (100 % no próprio bruto). É a redução de volume "
                 "medida pela Hipótese 1.")
panels[-1]["gridPos"]["h"] = 5
panels[-1]["fieldConfig"]["overrides"] = [{"matcher": {"id": "byName", "options": "do bruto"},
    "properties": [{"id": "unit", "value": "percent"}, {"id": "decimals", "value": 1}]}]

# Faixa de disponibilidade: fração recebida em cada intervalo (mínimo 2 min,
# 12 leituras esperadas). Intervalo sem nenhuma leitura vira 0 (fill 0).
panels.append({
    "type": "state-timeline", "title": "Disponibilidade", "id": nid(), "datasource": DS,
    "interval": "2m",
    "description": "Cada trecho é um intervalo do gráfico (no mínimo 2 min). OK: chegaram pelo menos 90 % das "
                   "leituras esperadas (a folga absorve pequenos atrasos); Parcial: chegaram algumas; "
                   "o intervalo em andamento fica em branco; "
                   "Sem dados: nenhuma (nó desligado, sem Wi-Fi, broker ou backend fora do ar, ou PMS sem quadro válido). "
                   "Nos modos deadband e SDT, mostra o fluxo bruto do mesmo nó.",
    "gridPos": {"h": 5, "w": 16, "x": 8, "y": 41},
    "targets": [target(
        "SELECT $__timeGroupAlias(time, $__interval, 0),\n"
        "       -- intervalo ainda em andamento: fica em branco até fechar\n"
        "       CASE WHEN $__timeGroup(time, $__interval) + $__interval_ms * interval '1 millisecond' > now() THEN NULL\n"
        "            ELSE count(*) * 10000.0 / $__interval_ms END AS \"Disponibilidade\"\n"
        "FROM readings WHERE $__timeFilter(time) AND " + RAW + "\nGROUP BY 1 ORDER BY 1")],
    "fieldConfig": {"defaults": {
        "color": {"mode": "fixed", "fixedColor": "text"},
        "custom": {"lineWidth": 0, "fillOpacity": 85},
        "mappings": [
            {"type": "value", "options": {"0": {"text": "Sem dados", "color": "red", "index": 0}}},
            {"type": "range", "options": {"from": 0.000001, "to": 0.9, "result": {"text": "Parcial", "color": "orange", "index": 1}}},
            {"type": "range", "options": {"from": 0.9, "to": 1000, "result": {"text": "OK", "color": "green", "index": 2}}}],
        "thresholds": {"mode": "absolute", "steps": [{"color": "text", "value": None}]}},
        "overrides": []},
    "options": {"showValue": "auto", "mergeValues": True, "alignValue": "center", "rowHeight": 0.8,
                "legend": {"showLegend": True, "displayMode": "list", "placement": "bottom"},
                "tooltip": {"mode": "single", "sort": "none"}}})
timeseries("Sinal Wi-Fi (RSSI)",
    "SELECT $__timeGroupAlias(time, $__interval, NULL), avg(rssi) AS \"RSSI\"\n"
    f"FROM readings {WHERE}\nGROUP BY 1 ORDER BY 1",
    0, 46, 24, 7, "suffix: dBm", [("RSSI", S1)], decimals=0,
    description="Intensidade do sinal Wi-Fi medida pelo ESP32. Abaixo de cerca de -80 dBm a conexão fica instável.")

# --- Eventos -------------------------------------------------------------------
# Listas das impressões e ventilações registradas (tools/impressao.sh e
# tools/ventilacao.sh) que tocam o período do dashboard. Os picos vêm do fluxo
# bruto do nó (RAW), no intervalo de cada impressão.
def table(title, sql, x, y, w, h, overrides, description=""):
    panels.append({"type": "table", "title": title, "id": nid(), "datasource": DS,
                   "description": description,
                   "gridPos": {"h": h, "w": w, "x": x, "y": y},
                   "targets": [target(sql, "table")],
                   "fieldConfig": {"defaults": {"custom": {"align": "auto", "cellOptions": {"type": "auto"}},
                                                "noValue": "-"},
                                   "overrides": overrides},
                   "options": {"showHeader": True, "cellHeight": "sm",
                               "footer": {"show": False, "reducer": ["sum"], "fields": ""}}})

def unit_override(name, unit, decimals=None):
    props = [{"id": "unit", "value": unit}]
    if decimals is not None: props.append({"id": "decimals", "value": decimals})
    return {"matcher": {"id": "byName", "options": name}, "properties": props}

BRT = "AT TIME ZONE 'America/Sao_Paulo'"
# Duração como "8h25" (horas totais; to_char com HH24 separaria os dias).
def dur(expr):
    return (f"floor(extract(epoch FROM {expr}) / 3600)::int || 'h' || "
            f"lpad((floor(extract(epoch FROM {expr}) / 60)::int % 60)::text, 2, '0')")
row("Eventos", 53)
table("Impressões",
    "WITH e AS (\n"
    "  SELECT started_at AS ini, least(coalesce(ended_at, now()), now()) AS fim, ended_at, filament, notes\n"
    "  FROM print_events\n"
    "  WHERE started_at < $__timeTo() AND coalesce(ended_at, now()) > $__timeFrom())\n"
    f"SELECT to_char(e.ini {BRT}, 'DD/MM HH24:MI') AS \"Início\",\n"
    "       CASE WHEN e.ended_at IS NULL THEN 'em andamento'\n"
    f"            WHEN e.ended_at > now() THEN to_char(e.ended_at {BRT}, 'DD/MM HH24:MI') || ' (previsto)'\n"
    f"            ELSE to_char(e.ended_at {BRT}, 'DD/MM HH24:MI') END AS \"Fim\",\n"
    "       " + dur("e.fim - e.ini") + " AS \"Duração\",\n"
    "       e.filament AS \"Filamento\", coalesce(e.notes, '') AS \"Observação\",\n"
    "       r.pm25 AS \"Pico PM2,5\", r.hcho AS \"Pico HCHO\", r.voc AS \"VOC máx.\",\n"
    "       round(v.min) AS \"Janela aberta\"\n"
    "FROM e\n"
    "CROSS JOIN LATERAL (\n"
    "  SELECT max(pm25) AS pm25, max(hcho) AS hcho, max(voc_index) AS voc FROM readings\n"
    f"  WHERE {RAW} AND time BETWEEN e.ini AND e.fim) r\n"
    "CROSS JOIN LATERAL (\n"
    "  SELECT coalesce(sum(extract(epoch FROM least(coalesce(ended_at, now()), e.fim) - greatest(started_at, e.ini))) / 60, 0) AS min\n"
    "  FROM ventilation_events WHERE started_at < e.fim AND coalesce(ended_at, now()) > e.ini) v\n"
    "ORDER BY e.ini DESC",
    0, 54, 24, 8,
    [unit_override("Pico PM2,5", UG, 0), unit_override("Pico HCHO", "suffix: mg/m³", 3),
     unit_override("VOC máx.", "none", 0), unit_override("Janela aberta", "suffix: min", 0)],
    description="Impressões registradas com tools/impressao.sh que tocam o período do dashboard (mais recentes "
                "primeiro). Picos: maior leitura do fluxo bruto do nó entre o início e o fim (ou agora, se em "
                "andamento). Janela aberta: minutos da impressão com ventilação registrada (diluição: picos menores).")
# Efeito de cada impressão nos sensores que NÃO se adaptam ao ambiente (o
# índice de VOC se adapta e fica instável depois de um reinício). Mesmo
# cálculo do simulador (impressoes_sensores.csv; ver o README dele):
#  - cada sinal suavizado pela média móvel de SUAVE_MIN min;
#  - base = média e desvio da série suavizada nos BASE_MIN min antes do início;
#  - Δ = pico da série suavizada até o fim + MARGEM_MIN menos a média da base
#    (no sraw_voc, a queda); z = Δ / desvio da base (mínimo = resolução);
#  - sinal quando z >= LIMIAR do sinal; forte = 2+ sinais, fraco = 1.
# O simulador mede os limiares nas janelas sem evento de cada período (percentil
# 95, piso 3). Aqui eles são CONSTANTES, copiadas da última análise para uma
# impressão de 2 h (linha "limiar" do impressoes_sensores.csv). Atualize-os
# quando houver mais dias de coleta. PROVISÓRIO.
BASE_MIN, MARGEM_MIN, SUAVE_MIN = 30, 10, 5
# Referência: simulador em 22/11/2026, janela de 2 h, 12 janelas sem evento (poucas).
LIMIARES = {"c": 12.0, "p": 3.7, "v": 20.1, "h": 3.0}
SINAIS = [("c", "count_03um / 100.0", 1, 0.01, "contagem"), ("p", "pm25", 1, 1, "PM2,5"),
          ("v", "sraw_voc", -1, 1, "sraw_voc"), ("h", "hcho", 1, 0.001, "HCHO")]
def efeito(n, expr):
    # série suavizada no trecho [início - base - suavização, fim + margem]
    return (f"(SELECT avg(v) FILTER (WHERE time < e.ini) AS m,\n"
            f"          stddev_samp(v) FILTER (WHERE time < e.ini) AS s,\n"
            f"          count(v) FILTER (WHERE time < e.ini) AS n,\n"
            f"          max(v) FILTER (WHERE time >= e.ini) AS pmax, min(v) FILTER (WHERE time >= e.ini) AS pmin\n"
            f"   FROM (SELECT time, avg({expr}) OVER (ORDER BY time RANGE BETWEEN interval '{SUAVE_MIN} min' PRECEDING AND CURRENT ROW) AS v\n"
            f"         FROM readings\n"
            f"         WHERE {RAW} AND {expr.split(' ')[0]} IS NOT NULL\n"
            f"           AND time >= e.ini - interval '{BASE_MIN + SUAVE_MIN} min'\n"
            f"           AND time <= e.fim + interval '{MARGEM_MIN} min') q\n"
            f"   WHERE time >= e.ini - interval '{BASE_MIN} min') x_{n}")
def ef_sql(n, d):
    return f"(x_{n}.pmax - x_{n}.m)" if d > 0 else f"(x_{n}.m - x_{n}.pmin)"
def z_sql(n, d, r):
    return f"(CASE WHEN x_{n}.n >= 10 THEN {ef_sql(n, d)} / greatest(coalesce(x_{n}.s, 0), {r}) END)"
cols = [f"       {ef_sql(n, d)} AS \"Δ {rot}\", {z_sql(n, d, r)} AS \"z {rot}\"" for n, expr, d, r, rot in SINAIS]
acima = " + ".join(f"(CASE WHEN {z_sql(n, d, r)} >= {LIMIARES[n]} THEN 1 ELSE 0 END)" for n, expr, d, r, rot in SINAIS)
resultado = (f"       CASE WHEN x_c.n IS NULL OR x_c.n < 10 THEN 'sem linha de base'\n"
             f"            WHEN {acima} >= 2 THEN 'forte'\n"
             f"            WHEN {acima} = 1 THEN 'fraco' ELSE 'não' END AS \"Resultado\",\n"
             "       concat_ws(', ', " + ", ".join(
                 f"CASE WHEN {z_sql(n, d, r)} >= {LIMIARES[n]} THEN '{rot}' END" for n, expr, d, r, rot in SINAIS)
             + ") AS \"Sinais\"")
table("Impressões: efeito nos sensores",
    "WITH e AS (\n"
    "  SELECT started_at AS ini, least(coalesce(ended_at, now()), now()) AS fim, filament\n"
    "  FROM print_events\n"
    "  WHERE started_at < $__timeTo() AND coalesce(ended_at, now()) > $__timeFrom())\n"
    f"SELECT to_char(e.ini {BRT}, 'DD/MM HH24:MI') AS \"Início\", e.filament AS \"Filamento\",\n"
    + ",\n".join(cols) + ",\n" + resultado + "\n"
    "FROM e,\n  LATERAL " + ",\n  LATERAL ".join(efeito(n, expr) for n, expr, d, r, rot in SINAIS) + "\n"
    "ORDER BY e.ini DESC",
    0, 62, 24, 8,
    [unit_override("Δ contagem", "suffix: /cm³", 1), unit_override("Δ PM2,5", UG, 1),
     unit_override("Δ sraw_voc", "suffix:  ticks", 0), unit_override("Δ HCHO", "suffix: mg/m³", 3)]
    + [unit_override(f"z {rot}", "none", 1) for n, expr, d, r, rot in SINAIS],
    description=f"Se a impressão aparece nos sensores que não se adaptam ao ambiente (o índice de VOC se adapta e "
                f"fica instável depois de um reinício). Cada sinal é suavizado pela média de {SUAVE_MIN} min. Δ: pico "
                f"durante a impressão (até {MARGEM_MIN} min depois do fim) menos a média dos {BASE_MIN} min "
                f"anteriores; no sraw_voc, a queda (ele cai com mais VOC). z: Δ dividido pela oscilação normal "
                f"desses {BASE_MIN} min. Há sinal quando z passa do limiar do sinal (contagem "
                f"{LIMIARES['c']:g}, PM2,5 {LIMIARES['p']:g}, sraw_voc {LIMIARES['v']:g}, HCHO {LIMIARES['h']:g}; "
                f"medidos em janelas sem impressão, onde só ~5% passam). Forte = 2 ou mais sinais; "
                f"fraco = 1. Tudo provisório; a análise completa é feita depois, sobre o fluxo bruto (pasta analise/), "
                f"com os limiares recalculados com todos os dados.")
table("Ventilações",
    "SELECT to_char(started_at AT TIME ZONE 'America/Sao_Paulo', 'DD/MM HH24:MI') AS \"Início\",\n"
    "       CASE WHEN ended_at IS NULL THEN 'em andamento'\n"
    "            WHEN ended_at > now() THEN to_char(ended_at AT TIME ZONE 'America/Sao_Paulo', 'DD/MM HH24:MI') || ' (previsto)'\n"
    "            ELSE to_char(ended_at AT TIME ZONE 'America/Sao_Paulo', 'DD/MM HH24:MI') END AS \"Fim\",\n"
    "       " + dur("least(coalesce(ended_at, now()), now()) - started_at") + " AS \"Duração\",\n"
    "       coalesce(notes, '') AS \"Observação\"\n"
    "FROM ventilation_events\n"
    "WHERE started_at < $__timeTo() AND coalesce(ended_at, now()) > $__timeFrom()\n"
    "ORDER BY started_at DESC",
    0, 70, 24, 6, [],
    description="Ventilações (janela aberta) registradas com tools/ventilacao.sh que tocam o período do dashboard.")

# --- Diagnóstico do sensor (linha recolhida) ----------------------------------
# Sinais brutos do SGP41 e tempo ligado do nó, para diagnóstico durante o
# desenvolvimento (não para quem acompanha a qualidade do ar). Sempre do fluxo
# bruto do nó (RAW). Recolhida por padrão: os painéis ficam dentro da linha.
DIAG_WHERE = f"WHERE $__timeFilter(time) AND {RAW}"
antes = len(panels)
timeseries("SGP41: sinal bruto de VOC (sraw_voc)",
    "SELECT $__timeGroupAlias(time, $__interval, NULL), avg(sraw_voc) AS \"sraw_voc\"\n"
    f"FROM readings {DIAG_WHERE}\nGROUP BY 1 ORDER BY 1",
    0, 77, 12, 8, "none", [("sraw_voc", S1)], decimals=0,
    description="Sinal bruto do sensor de óxido metálico do SGP41, em ticks (proporcional ao logaritmo da "
                "resistência; compensado em T/UR pelo chip). CAI quando há mais VOC. Não é concentração e o valor "
                "absoluto muda de sensor para sensor: compare só variações. Não se adapta ao ambiente, ao contrário "
                "do índice de VOC, então serve para separar um aumento real de gás de um efeito do algoritmo (por "
                "exemplo, nas horas seguintes a um reinício).")
timeseries("SGP41: sinal bruto de NOx (sraw_nox)",
    "SELECT $__timeGroupAlias(time, $__interval, NULL), avg(sraw_nox) AS \"sraw_nox\"\n"
    f"FROM readings {DIAG_WHERE}\nGROUP BY 1 ORDER BY 1",
    12, 77, 12, 8, "none", [("sraw_nox", S1)], decimals=0,
    description="Sinal bruto do sensor de NOx do SGP41, em ticks. SOBE com gases oxidantes (NO2, ozônio). Como o "
                "de VOC, não é concentração: compare só variações.")
stat("Tempo ligado do nó (uptime)",
     # Formatado em português no SQL: a unidade de duração do Grafana sai em inglês ("1 hour").
     "SELECT CASE WHEN s >= 86400 THEN s / 86400 || ' d ' || s % 86400 / 3600 || ' h'\n"
     "            WHEN s >= 3600 THEN s / 3600 || ' h ' || s % 3600 / 60 || ' min'\n"
     "            WHEN s >= 60 THEN s / 60 || ' min'\n"
     "            ELSE s || ' s' END AS ligado\n"
     f"FROM (SELECT uptime_s::bigint AS s FROM readings WHERE {RAW} ORDER BY time DESC LIMIT 1) u",
     0, 85, 8, fields="/^ligado$/",
     description="Tempo desde o último boot do ESP32 (último valor recebido). Se for curto, o nó reiniciou há "
                 "pouco (gravação, falta de energia, travamento): o índice de VOC ainda está reaprendendo a "
                 "referência (o NOx, por mais tempo).")
filhos = panels[antes:]
del panels[antes:]
row("Diagnóstico do sensor", 76)
panels[-1]["collapsed"] = True
panels[-1]["panels"] = filhos

NODE_QUERY = ("SELECT node_id FROM sensor_node "
              "ORDER BY (SELECT max(time) FROM readings r WHERE r.node_id = sensor_node.node_id) DESC NULLS LAST")
dash = {
    "uid": "telemetria", "title": "Telemetria (nó sensor)", "tags": ["telemetria"],
    "timezone": "browser", "schemaVersion": 39, "version": 1, "editable": False,
    "refresh": "10s", "time": {"from": "now-6h", "to": "now"},
    # Página separada com os valores esperados de cada painel (guia.json).
    "links": [{"title": "Guia de leitura", "type": "link", "url": "/d/guia-telemetria",
               "icon": "info", "targetBlank": False, "keepTime": False, "includeVars": False,
               "asDropdown": False, "tags": [], "tooltip": "Valores esperados de cada painel e referências"},
              # Formulários de impressão e ventilação (registro.json).
              {"title": "Registrar eventos", "type": "link", "url": "/d/registro",
               "icon": "plus", "targetBlank": False, "keepTime": False, "includeVars": False,
               "asDropdown": False, "tags": [], "tooltip": "Iniciar/encerrar impressão, abrir/fechar janela"}],
    "description": "Leituras do nó sensor (PMS5003ST + SGP41) gravadas pelo backend no TimescaleDB.",
    "annotations": {"list": [
        {"builtIn": 1, "datasource": {"type": "grafana", "uid": "-- Grafana --"}, "enable": True,
         "hide": True, "iconColor": "rgba(0, 211, 255, 1)", "name": "Annotations & Alerts", "type": "dashboard"},
        # Impressões registradas por tools/impressao.sh: faixa do início ao fim
        # (até "agora" se ainda estiver em andamento) em todos os gráficos.
        {"name": "Impressões", "enable": True, "hide": False, "iconColor": "#f2cc0c", "datasource": DS,
         "target": {"refId": "Anno", "datasource": DS, "editorMode": "code", "format": "table", "rawQuery": True,
                    "rawSql": "SELECT started_at AS time, coalesce(ended_at, now()) AS timeend,\n"
                              "       'Impressão: ' || filament || coalesce(' (' || notes || ')', '')\n"
                              "         || CASE WHEN ended_at IS NULL THEN ' - em andamento'\n"
                              "                 WHEN ended_at > now() THEN ' - em andamento, término previsto às '\n"
                              "                      || to_char(ended_at AT TIME ZONE 'America/Sao_Paulo', 'HH24:MI')\n"
                              "                 ELSE '' END AS text,\n"
                              "       filament AS tags\n"
                              "FROM print_events\n"
                              "WHERE started_at < $__timeTo() AND coalesce(ended_at, now()) > $__timeFrom()\n"
                              "ORDER BY started_at"}},
        # Reinícios do ESP32: o uptime_s cai em relação à leitura anterior do
        # fluxo bruto. Linha vertical (anotação sem fim) no horário do boot,
        # que é o horário da leitura menos o uptime_s. Depois de um reinício o
        # índice de VOC reaprende a referência por horas.
        {"name": "Reinícios do ESP32", "enable": True, "hide": False, "iconColor": "#b877d9", "datasource": DS,
         "target": {"refId": "Boot", "datasource": DS, "editorMode": "code", "format": "table", "rawQuery": True,
                    "rawSql": "SELECT time - make_interval(secs => uptime_s) AS time,\n"
                              "       'ESP32 reiniciado às ' || to_char((time - make_interval(secs => uptime_s)) AT TIME ZONE 'America/Sao_Paulo', 'DD/MM HH24:MI')\n"
                              "         || ' (índice de VOC reaprende por horas)' AS text,\n"
                              "       'reinício' AS tags\n"
                              "FROM (SELECT time, uptime_s, lag(uptime_s) OVER (ORDER BY time) AS anterior\n"
                              "      FROM readings\n"
                              "      WHERE " + RAW + "\n"
                              "        AND time BETWEEN $__timeFrom()::timestamptz - interval '1 hour' AND $__timeTo()::timestamptz) r\n"
                              "WHERE uptime_s < anterior\n"
                              "ORDER BY 1"}},
        # Alertas do backend (tabela alerts): faixa vermelha da entrada em
        # "alerta" até a volta ao "normal" (ou até agora). O texto é o mesmo
        # enviado por e-mail; "[não enviado]" quando o envio está desligado ou falhou.
        {"name": "Alertas", "enable": True, "hide": False, "iconColor": "#e02f44", "datasource": DS,
         "target": {"refId": "Alert", "datasource": DS, "editorMode": "code", "format": "table", "rawQuery": True,
                    "rawSql": "SELECT a.time, coalesce(n.time, now()) AS timeend,\n"
                              "       a.message || CASE WHEN n.time IS NULL THEN ' (ainda em alerta)' ELSE '' END\n"
                              "         || CASE WHEN a.sent THEN '' ELSE ' [não enviado]' END AS text,\n"
                              "       a.rule AS tags\n"
                              "FROM alerts a\n"
                              "LEFT JOIN LATERAL (SELECT time FROM alerts n\n"
                              "                   WHERE n.node_id = a.node_id AND n.rule = a.rule\n"
                              "                     AND n.state = 'normal' AND n.time > a.time\n"
                              "                   ORDER BY n.time LIMIT 1) n ON true\n"
                              "WHERE a.state = 'alerta' AND a.node_id = '$node'\n"
                              "  AND a.time < $__timeTo() AND coalesce(n.time, now()) > $__timeFrom()\n"
                              "ORDER BY a.time"}},
        # Ventilações registradas por tools/ventilacao.sh (janela aberta).
        {"name": "Ventilação", "enable": True, "hide": False, "iconColor": "#4fb3e8", "datasource": DS,
         "target": {"refId": "Vent", "datasource": DS, "editorMode": "code", "format": "table", "rawQuery": True,
                    "rawSql": "SELECT started_at AS time, coalesce(ended_at, now()) AS timeend,\n"
                              "       'Ventilação (janela aberta)' || coalesce(': ' || notes, '')\n"
                              "         || CASE WHEN ended_at IS NULL THEN ' - em andamento'\n"
                              "                 WHEN ended_at > now() THEN ' - em andamento, fechamento previsto às '\n"
                              "                      || to_char(ended_at AT TIME ZONE 'America/Sao_Paulo', 'HH24:MI')\n"
                              "                 ELSE '' END AS text,\n"
                              "       'ventilação' AS tags\n"
                              "FROM ventilation_events\n"
                              "WHERE started_at < $__timeTo() AND coalesce(ended_at, now()) > $__timeFrom()\n"
                              "ORDER BY started_at"}}]},
    # Nó (tabela sensor_node; o que enviou por último vem primeiro) e modo de
    # envio (o experimento compara os três modos do mesmo nó).
    "templating": {"list": [
        {"type": "query", "name": "node", "label": "Nó", "datasource": DS,
         "query": NODE_QUERY, "definition": NODE_QUERY,
         "refresh": 2, "includeAll": False, "multi": False, "sort": 0},
        {"type": "custom", "name": "modo", "label": "Modo de envio", "query": "bruto,deadband,sdt",
         "current": {"text": "bruto", "value": "bruto", "selected": True},
         "options": [{"text": m, "value": m, "selected": m == "bruto"} for m in ("bruto", "deadband", "sdt")],
         "includeAll": False, "multi": False}]},
    "panels": panels,
}
SAIDA = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "dashboards", "telemetria.json")
with open(SAIDA, "w", encoding="utf-8") as arq:
    json.dump(dash, arq, ensure_ascii=False, indent=2)
    arq.write("\n")
print(len(panels), "painéis")
