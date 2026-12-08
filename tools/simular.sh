#!/usr/bin/env bash
# Simula o processamento de borda (deadband e SDT) sobre as leituras BRUTAS
# gravadas no banco, com o mesmo código do firmware (firmware-v2/src/core).
#
#   tools/simular.sh [--banco azure|local] [--no ID] [--de "AAAA-MM-DD HH:MM"]
#                    [--ate "AAAA-MM-DD HH:MM"] [opções do simulador]
#
# --banco: de onde exportar os dados. Padrão: azure (desde 24/11/2026 os dados
# vão para o PostgreSQL do Azure; usa infra/azure.env, e o seu IP precisa estar
# liberado no firewall do banco). "local" lê o banco do PC (contêiner db), que
# tem só os dados até a migração.
#
# Opções do simulador (valor ou lista separada por vírgula; todas as
# combinações são simuladas; padrão = valores provisórios de config.h):
#   --pm25 5          limiar do deadband / desvio E do SDT para PM2,5 (µg/m³)
#   --hcho 0.01       idem para HCHO (mg/m³)
#   --voc 10          idem para o índice de VOC
#   --alfa 0.5        suavização EMA do deadband (1 = sem suavização)
#   --confirmacao 1   amostras seguidas fora da banda (histerese)
#   --heartbeat 600   envio forçado sem variação, em segundos (0 = desligado)
#   --margem 10       minutos depois do fim de cada impressão ainda avaliados
#   --congelado 12    leituras seguidas idênticas do PMS tratadas como sem leitura (0 = desliga)
#   --base 30 --suave 5 --percentil 95 --z 3
#                     efeito nos sensores: base antes da impressão (min), média móvel (min),
#                     percentil do limiar nas janelas sem evento e piso do z (PROVISÓRIO)
#
# Exemplos:
#   tools/simular.sh
#   tools/simular.sh --de "2026-11-23 00:00" --pm25 2,3,4,5,6 --alfa 1,0.5
#
# Horários em --de/--ate são de Brasília. Sem --no, usa o nó que publicou por
# último (sempre o fluxo bruto dele: stream = 'bruto'). Os resultados ficam em analise/<data-hora>/:
# resumo.csv (uma linha por combinação), impressoes_resultado.csv (uma linha
# por combinação e impressão, com os minutos de ventilação em cada uma),
# impressoes_sensores.csv (efeito de cada impressão nos sensores) e os
# dados exportados (leituras.csv, impressoes.csv, ventilacoes.csv).
set -euo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
set -a; . "$SRC_DIR/.env"; set +a
SIM_DIR="$SRC_DIR/firmware-v2/tools/simulador"

BANCO="azure"
DISPOSITIVO=""
DE=""
ATE=""
SIM_ARGS=()
while [[ $# -gt 0 ]]; do
  case "$1" in
    --banco) BANCO="$2"; shift 2 ;;
    --no|--dispositivo) DISPOSITIVO="${2%-deadband}"; DISPOSITIVO="${DISPOSITIVO%-sdt}"; shift 2 ;;
    --de) DE="$2"; shift 2 ;;
    --ate) ATE="$2"; shift 2 ;;
    -h|--help) sed -n '2,36p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) SIM_ARGS+=("$1"); shift ;;
  esac
done

case "$BANCO" in
  local)
    psql_db() {
      docker exec -i db psql -X -q -v ON_ERROR_STOP=1 -U "$POSTGRES_USER" -d "$POSTGRES_DB" "$@"
    }
    ;;
  azure)
    [[ -f "$SRC_DIR/infra/azure.env" ]] || { echo "Falta infra/azure.env (ou use --banco local)." >&2; exit 1; }
    set -a; . "$SRC_DIR/infra/azure.env"; set +a
    # Cliente psql da mesma imagem do banco local (já baixada; não precisa do
    # contêiner db rodando). A senha vai por variável de ambiente.
    psql_db() {
      PGPASSWORD="$AZ_PG_SENHA" docker run --rm -i \
        -e PGPASSWORD -e PGHOST="$AZ_PG_SERVIDOR.postgres.database.azure.com" -e PGSSLMODE=require \
        timescale/timescaledb:2.17.2-pg16 \
        psql -X -q -v ON_ERROR_STOP=1 -U "$POSTGRES_USER" -d "$POSTGRES_DB" "$@"
    }
    ;;
  *) echo "--banco: use azure ou local" >&2; exit 1 ;;
esac

if [[ -z "$DISPOSITIVO" ]]; then
  DISPOSITIVO=$(psql_db -t -A <<'SQL'
SELECT node_id FROM readings WHERE stream = 'bruto'
GROUP BY node_id ORDER BY max(time) DESC LIMIT 1;
SQL
)
  [[ -n "$DISPOSITIVO" ]] || { echo "Nenhuma leitura no banco." >&2; exit 1; }
fi

SAIDA="$SRC_DIR/analise/$(date +%Y%m%d-%H%M%S)"
mkdir -p "$SAIDA"

# Filtro de período (Brasília -> timestamptz); vazio = sem limite.
FILTRO="node_id = :'dev' AND stream = 'bruto'
  AND (:'de' = '' OR time >= NULLIF(:'de', '')::timestamp AT TIME ZONE 'America/Sao_Paulo')
  AND (:'ate' = '' OR time < NULLIF(:'ate', '')::timestamp AT TIME ZONE 'America/Sao_Paulo')"

psql_db -v dev="$DISPOSITIVO" -v de="$DE" -v ate="$ATE" > "$SAIDA/leituras.csv" <<SQL
COPY (
  SELECT (extract(epoch FROM time) * 1000)::bigint AS t_ms, pm1, pm25, pm10, count_03um,
         temperature, humidity, hcho, iqar, voc_index, nox_index, sraw_voc, sraw_nox,
         uptime_s, rssi
  FROM readings WHERE $FILTRO
  ORDER BY time
) TO STDOUT WITH CSV HEADER;
SQL

# Impressões que se sobrepõem ao período (as em andamento entram até agora).
psql_db -v de="$DE" -v ate="$ATE" > "$SAIDA/impressoes.csv" <<'SQL'
COPY (
  SELECT (extract(epoch FROM started_at) * 1000)::bigint AS inicio_ms,
         (extract(epoch FROM least(coalesce(ended_at, now()), now())) * 1000)::bigint AS fim_ms,
         filament AS filamento
  FROM print_events
  WHERE (:'ate' = '' OR started_at < NULLIF(:'ate', '')::timestamp AT TIME ZONE 'America/Sao_Paulo')
    AND (:'de' = '' OR coalesce(ended_at, now()) > NULLIF(:'de', '')::timestamp AT TIME ZONE 'America/Sao_Paulo')
  ORDER BY started_at
) TO STDOUT WITH CSV HEADER;
SQL

# Ventilações (janela aberta) no período, do mesmo jeito.
psql_db -v de="$DE" -v ate="$ATE" > "$SAIDA/ventilacoes.csv" <<'SQL'
COPY (
  SELECT (extract(epoch FROM started_at) * 1000)::bigint AS inicio_ms,
         (extract(epoch FROM least(coalesce(ended_at, now()), now())) * 1000)::bigint AS fim_ms
  FROM ventilation_events
  WHERE (:'ate' = '' OR started_at < NULLIF(:'ate', '')::timestamp AT TIME ZONE 'America/Sao_Paulo')
    AND (:'de' = '' OR coalesce(ended_at, now()) > NULLIF(:'de', '')::timestamp AT TIME ZONE 'America/Sao_Paulo')
  ORDER BY started_at
) TO STDOUT WITH CSV HEADER;
SQL

make -s -C "$SIM_DIR" simulador
echo "Nó: $DISPOSITIVO (fluxo bruto)   período: ${DE:-início} a ${ATE:-agora} (Brasília)"
"$SIM_DIR/simulador" --leituras "$SAIDA/leituras.csv" --impressoes "$SAIDA/impressoes.csv" \
  --ventilacoes "$SAIDA/ventilacoes.csv" \
  --saida "$SAIDA" --id "$DISPOSITIVO" --prefixo "$MQTT_TOPIC_PREFIX" "${SIM_ARGS[@]+"${SIM_ARGS[@]}"}"
