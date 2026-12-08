#!/usr/bin/env python3
# Gera dashboards/registro.json ("Registrar eventos"): formulários para
# iniciar/encerrar impressões e abrir/fechar a janela (ventilação, um botão só), com as
# mesmas regras de tools/impressao.sh e tools/ventilacao.sh, e as listas dos
# últimos eventos.
#
# Os formulários usam o plugin Business Forms (embutido na imagem do Grafana,
# grafana/Dockerfile) e gravam pela fonte de dados "Eventos (escrita)"
# (usuário eventos_writer, que só grava em print_events e ventilation_events).
# A regra de não sobreposição está no banco (db/migrations/005), então vale
# aqui e nos scripts.
#
# O plugin monta o SQL substituindo ${payload.x} pelo valor do campo (não há
# consulta parametrizada pela fonte de dados). Por isso o getPayload abaixo
# dobra as aspas simples dos textos e converte os números para inteiros >= 0.
#
# O JSON é a fonte que o Grafana carrega (provisionado, sem salvar pela
# interface); este script é o jeito de editá-lo. Altere aqui e rode:
#   python3 grafana/tools/gerar_registro.py
# Saída padrão: ../dashboards/registro.json (ou o caminho passado como argumento).
import json, os, sys

ESCRITA = {"type": "grafana-postgresql-datasource", "uid": "eventos"}
LEITURA = {"type": "grafana-postgresql-datasource", "uid": "timescaledb"}
BRT = "AT TIME ZONE 'America/Sao_Paulo'"

panels = []
def nid():
    return len(panels) + 1

# Valores dos campos -> payload. Textos com aspas dobradas; números inteiros >= 0.
GET_PAYLOAD = """const v = {};
context.panel.elements.forEach((e) => { v[e.id] = e.value; });
const txt = (x) => String(x === undefined || x === null ? '' : x).trim().replace(/'/g, "''");
const num = (x) => { const n = Math.round(Number(x)); return Number.isFinite(n) && n > 0 ? n : 0; };
return {
  filamento: txt(v.filamento),
  obs: txt(v.obs),
  ha: num(v.ha),
  dur: num(v.horas) * 60 + num(v.minutos),
};"""

# Resultado: a consulta devolve uma linha com a mensagem (coluna msg). Erros do
# banco viram mensagens em português.
def update_code(titulo, nome_evento):
    return f"""const r = context.panel.response;
const err = (r && ((r.errors && r.errors[0] && r.errors[0].message) || (r.error && r.error.message))) || '';
if (r && r.state === 'Done' && !err) {{
  let msg = 'Registrado.';
  try {{ const f = r.data[0].fields[0]; msg = f.values.get ? f.values.get(0) : f.values[0]; }} catch (e) {{}}
  if (String(msg).startsWith('Nenhuma')) {{
    context.grafana.notifyError(['{titulo}', msg]);
  }} else {{
    context.grafana.notifySuccess(['{titulo}', msg]);
  }}
  // atualiza as listas e o estado da janela
  if (context.grafana.refresh) context.grafana.refresh();
}} else {{
  let m = err || (r && r.state) || 'erro desconhecido';
  if (m.includes('no_overlap')) m = 'Sobrepõe outra {nome_evento} registrada. Encerre ou cancele a outra antes.';
  else if (m.includes('one_open_idx')) m = 'Já há uma {nome_evento} em andamento. Encerre-a antes.';
  else if (m.includes('filament')) m = 'Escolha ou digite o filamento.';
  context.grafana.notifyError(['{titulo}', m]);
}}"""

def sql_target(raw, ds=ESCRITA):
    return {"refId": "A", "datasource": ds, "editorMode": "code", "format": "table",
            "rawQuery": True, "rawSql": raw}

def number(id_, title, tooltip, value=0):
    return {"id": id_, "uid": id_, "title": title, "type": "number", "labelWidth": 20,
            "value": value, "tooltip": tooltip}

def text(id_, title, tooltip):
    return {"id": id_, "uid": id_, "title": title, "type": "string", "labelWidth": 20,
            "value": "", "tooltip": tooltip}

def form(title, x, y, w, h, elements, sql, botao, icone, nome_evento, description):
    panels.append({
        "type": "volkovlabs-form-panel", "title": title, "id": nid(), "datasource": ESCRITA,
        "description": description,
        "gridPos": {"h": h, "w": w, "x": x, "y": y},
        "options": {
            "layout": {"variant": "single", "orientation": "vertical", "padding": 10, "sections": []},
            "buttonGroup": {"orientation": "left", "size": "md"},
            "submit": {"text": botao, "variant": "primary", "icon": icone,
                       "backgroundColor": "purple", "foregroundColor": "yellow"},
            "reset": {"variant": "hidden", "text": "Limpar", "icon": "process",
                      "backgroundColor": "purple", "foregroundColor": "yellow"},
            "resetAction": {"mode": "initial", "code": "", "confirm": False,
                            "getPayload": "return {}", "payload": {}},
            "saveDefault": {"variant": "hidden", "text": "Salvar", "icon": "save"},
            # Sem consulta inicial: os campos começam com os valores padrão. O
            # código inicial roda mesmo assim e habilita o botão: no modo
            # "auto" o plugin só habilitaria o envio depois de algum campo
            # mudar, e aqui todos os campos são opcionais (ou já têm padrão).
            "initial": {"method": "-", "code": "context.panel.enableSubmit();", "contentType": "application/json",
                        "getPayload": "return {}", "payload": {}, "payloadMode": "all",
                        "highlight": False, "highlightColor": "red"},
            "update": {"method": "datasource", "datasource": "Eventos (escrita)",
                       "payloadMode": "custom", "getPayload": GET_PAYLOAD,
                       "payload": sql_target(sql), "code": update_code(title, nome_evento),
                       "confirm": False, "contentType": "application/json"},
            "updateEnabled": "manual", "sync": True, "elementValueChanged": "",
            "confirmModal": {"body": "Confirmar?", "cancel": "Cancelar", "confirm": "Confirmar",
                             "title": "Confirmar",
                             "columns": {"include": ["name", "oldValue", "newValue"], "name": "Campo",
                                         "newValue": "Novo", "oldValue": "Antigo"},
                             "elementDisplayMode": "modified"},
            "elements": elements}})

HA = number("ha", "Começou há (min)", "Esqueceu de registrar na hora? Informe há quantos minutos foi.")
HA_FIM = number("ha", "Terminou há (min)", "Se encerrou antes de registrar, informe há quantos minutos foi.")
OBS = text("obs", "Observação", "Texto livre e opcional (peça, temperaturas, falhas...).")

# Mesmas regras de tools/impressao.sh: início agora (ou há N min); com duração,
# o fim já fica registrado.
INICIO = "now() - make_interval(mins => ${payload.ha})"
form("Iniciar impressão", 0, 0, 12, 14, [
        {"id": "filamento", "uid": "filamento", "title": "Filamento", "type": "select", "labelWidth": 20,
         "allowCustomValue": True, "value": "PLA",
         "tooltip": "Escolha ou digite outro.",
         "options": [{"id": f, "label": f, "value": f} for f in ("PLA", "PETG", "ABS", "ASA", "TPU")]},
        number("horas", "Duração (h)", "Tempo informado pelo fatiador. 0 h e 0 min = sem duração (encerre depois)."),
        number("minutos", "Duração (min)", "Tempo informado pelo fatiador."),
        HA, OBS],
    "WITH i AS (\n"
    "  INSERT INTO print_events (started_at, ended_at, filament, notes)\n"
    f"  VALUES ({INICIO},\n"
    f"          CASE WHEN ${{payload.dur}} > 0 THEN {INICIO} + make_interval(mins => ${{payload.dur}}) END,\n"
    "          NULLIF('${payload.filamento}', ''), NULLIF('${payload.obs}', ''))\n"
    "  RETURNING filament, started_at, ended_at)\n"
    f"SELECT 'Impressão de ' || filament || ' iniciada às ' || to_char(started_at {BRT}, 'HH24:MI')\n"
    f"       || coalesce(', término previsto às ' || to_char(ended_at {BRT}, 'HH24:MI'),\n"
    "                   ' (sem duração: encerre ao terminar)') AS msg\n"
    "FROM i",
    "Iniciar impressão", "play", "impressão",
    "Registra o início de uma impressão (como tools/impressao.sh inicio). Com a duração do fatiador, o fim já "
    "fica registrado e não é preciso encerrar. Não aceita sobreposição com outra impressão.")

form("Encerrar impressão", 12, 0, 12, 14, [HA_FIM, OBS],
    "WITH alvo AS (\n"
    "  SELECT id FROM print_events WHERE ended_at IS NULL OR ended_at > now()\n"
    "  ORDER BY started_at DESC LIMIT 1\n"
    "), f AS (\n"
    "  UPDATE print_events p\n"
    "  SET ended_at = greatest(now() - make_interval(mins => ${payload.ha}), p.started_at + interval '1 second'),\n"
    "      notes = CASE WHEN '${payload.obs}' = '' THEN p.notes ELSE concat_ws(' | ', p.notes, '${payload.obs}') END\n"
    "  FROM alvo WHERE p.id = alvo.id\n"
    "  RETURNING p.filament, p.started_at, p.ended_at)\n"
    "SELECT CASE WHEN count(*) = 0 THEN 'Nenhuma impressão em andamento.'\n"
    "       ELSE 'Impressão de ' || min(filament) || ' encerrada, duração '\n"
    "            || floor(extract(epoch FROM max(ended_at - started_at)) / 3600)::int || 'h'\n"
    "            || lpad((floor(extract(epoch FROM max(ended_at - started_at)) / 60)::int % 60)::text, 2, '0') END AS msg\n"
    "FROM f",
    "Encerrar impressão", "square-shape", "impressão",
    "Encerra a impressão em andamento agora (ou há N min), mesmo que ela tenha duração prevista: use quando "
    "parar antes (falha) ou quando foi iniciada sem duração. A observação é somada à existente.")

# Janela: um botão só (liga/desliga). Se há uma ventilação em andamento, ela é
# encerrada; senão, uma nova é aberta (sem duração). Mesmas regras de
# tools/ventilacao.sh fechar / abrir.
form("Janela (ventilação)", 0, 14, 12, 9, [
        number("ha", "Foi há (min)", "Esqueceu de registrar na hora? Informe há quantos minutos abriu ou fechou."),
        text("obs", "Observação", "Texto livre e opcional (quanto abriu, ventilador, o que fez antes...).")],
    "WITH aberta AS (\n"
    "  SELECT id FROM ventilation_events WHERE ended_at IS NULL OR ended_at > now()\n"
    "  ORDER BY started_at DESC LIMIT 1\n"
    "), fecha AS (\n"
    "  UPDATE ventilation_events v\n"
    "  SET ended_at = greatest(now() - make_interval(mins => ${payload.ha}), v.started_at + interval '1 second'),\n"
    "      notes = CASE WHEN '${payload.obs}' = '' THEN v.notes ELSE concat_ws(' | ', v.notes, '${payload.obs}') END\n"
    "  FROM aberta WHERE v.id = aberta.id\n"
    "  RETURNING v.started_at, v.ended_at\n"
    "), abre AS (\n"
    "  INSERT INTO ventilation_events (started_at, notes)\n"
    f"  SELECT {INICIO}, NULLIF('${{payload.obs}}', '')\n"
    "  WHERE NOT EXISTS (SELECT 1 FROM aberta)\n"
    "  RETURNING started_at)\n"
    "SELECT coalesce(\n"
    f"  (SELECT 'Janela fechada às ' || to_char(ended_at {BRT}, 'HH24:MI') || ', ficou aberta '\n"
    "          || floor(extract(epoch FROM ended_at - started_at) / 3600)::int || 'h'\n"
    "          || lpad((floor(extract(epoch FROM ended_at - started_at) / 60)::int % 60)::text, 2, '0') FROM fecha),\n"
    f"  (SELECT 'Janela aberta às ' || to_char(started_at {BRT}, 'HH24:MI') FROM abre)) AS msg",
    "Abrir / fechar janela", "exchange-alt", "ventilação",
    "Um botão só: se a janela está registrada como aberta, registra o fechamento; senão, registra a abertura "
    "(sem duração). O estado atual aparece ao lado.")

# Estado atual da janela (leitura).
panels.append({
    "type": "stat", "title": "Janela agora", "id": nid(), "datasource": LEITURA,
    "gridPos": {"h": 9, "w": 12, "x": 12, "y": 14},
    "targets": [sql_target(
        "SELECT coalesce(\n"
        f"  (SELECT 'Aberta desde ' || to_char(started_at {BRT}, 'HH24:MI')\n"
        f"          || coalesce(' (fecha às ' || to_char(ended_at {BRT}, 'HH24:MI') || ')', '')\n"
        "   FROM ventilation_events WHERE ended_at IS NULL OR ended_at > now()\n"
        "   ORDER BY started_at DESC LIMIT 1),\n"
        "  'Fechada') AS estado", LEITURA)],
    "fieldConfig": {"defaults": {
        "color": {"mode": "thresholds"},
        "thresholds": {"mode": "absolute", "steps": [{"color": "text", "value": None}]},
        "mappings": [{"type": "regex", "options": {"pattern": "^Aberta.*", "result": {"color": "#4fb3e8", "index": 0}}}]},
        "overrides": []},
    "options": {"reduceOptions": {"calcs": ["lastNotNull"], "fields": "/^estado$/", "values": False},
                "colorMode": "background", "graphMode": "none", "textMode": "value",
                "justifyMode": "center", "orientation": "auto"}})

# Listas dos últimos eventos (leitura, com o usuário somente leitura).
def fim_sql(col):
    return (f"CASE WHEN {col} IS NULL THEN 'em andamento'\n"
            f"            WHEN {col} > now() THEN to_char({col} {BRT}, 'DD/MM HH24:MI') || ' (previsto)'\n"
            f"            ELSE to_char({col} {BRT}, 'DD/MM HH24:MI') END")

def lista(title, sql, x, y, w, h):
    panels.append({"type": "table", "title": title, "id": nid(), "datasource": LEITURA,
                   "gridPos": {"h": h, "w": w, "x": x, "y": y},
                   "targets": [sql_target(sql, LEITURA)],
                   "fieldConfig": {"defaults": {"noValue": "-"}, "overrides": []},
                   "options": {"showHeader": True, "cellHeight": "sm",
                               "footer": {"show": False, "reducer": ["sum"], "fields": ""}}})

lista("Últimas impressões",
    f"SELECT to_char(started_at {BRT}, 'DD/MM HH24:MI') AS \"Início\",\n"
    f"       {fim_sql('ended_at')} AS \"Fim\",\n"
    "       filament AS \"Filamento\", coalesce(notes, '') AS \"Observação\"\n"
    "FROM print_events ORDER BY started_at DESC LIMIT 10",
    0, 23, 12, 9)
lista("Últimas ventilações",
    f"SELECT to_char(started_at {BRT}, 'DD/MM HH24:MI') AS \"Início\",\n"
    f"       {fim_sql('ended_at')} AS \"Fim\",\n"
    "       coalesce(notes, '') AS \"Observação\"\n"
    "FROM ventilation_events ORDER BY started_at DESC LIMIT 10",
    12, 23, 12, 9)

dash = {"uid": "registro", "title": "Registrar eventos", "tags": ["telemetria"],
        "timezone": "browser", "schemaVersion": 39, "version": 1, "editable": False,
        "refresh": "10s", "time": {"from": "now-24h", "to": "now"}, "timepicker": {"hidden": True},
        "description": "Formulários para registrar impressões e ventilações (mesmas regras dos scripts tools/impressao.sh e tools/ventilacao.sh).",
        "links": [{"title": "Telemetria (nó sensor)", "type": "link", "url": "/d/telemetria",
                   "icon": "dashboard", "targetBlank": False, "keepTime": False, "includeVars": False,
                   "asDropdown": False, "tags": [], "tooltip": "Voltar ao dashboard"}],
        "annotations": {"list": []}, "templating": {"list": []}, "panels": panels}

SAIDA = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "dashboards", "registro.json")
with open(SAIDA, "w", encoding="utf-8") as arq:
    json.dump(dash, arq, ensure_ascii=False, indent=2)
    arq.write("\n")
print(len(panels), "painéis")
