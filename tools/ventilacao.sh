#!/usr/bin/env bash
# Registra as ventilações (janela aberta) na tabela ventilation_events.
#
#   tools/ventilacao.sh abrir [observação] [--duracao TEMPO] [--ha MIN]
#   tools/ventilacao.sh fechar [observação] [--ha MIN]
#   tools/ventilacao.sh cancelar          # apaga a ventilação em andamento
#   tools/ventilacao.sh lista [N]         # últimas N ventilações (padrão 10)
#
# --duracao TEMPO  quanto tempo a janela vai ficar aberta: o fechamento já fica
#                  registrado e não é preciso rodar "fechar". Formatos: 2h30,
#                  2h, 1:45, 90min ou 90 (minutos).
# --ha MIN         registra o horário de MIN minutos atrás (esqueceu de marcar).
# "fechar" encerra a ventilação em andamento agora (ou --ha MIN atrás), mesmo
# que ela tenha duração prevista.
#
# A ventilação pode coincidir com uma impressão; só não pode sobrepor outra
# ventilação.
#
# Exemplos:
#   tools/ventilacao.sh abrir "janela toda aberta"
#   tools/ventilacao.sh abrir --duracao 30min --ha 5
#   tools/ventilacao.sh fechar
set -euo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
set -a; . "$SRC_DIR/.env"; set +a

uso() { sed -n '2,22p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 1; }
erro() { echo "$1" >&2; exit 1; }

# Converte a duração para minutos: 2h30, 2h, 1:45, 90min, 90m ou 90.
duracao_em_minutos() {
  local d="${1,,}"
  if   [[ "$d" =~ ^([0-9]+)h([0-9]{1,2})(min|m)?$ ]]; then echo $(( BASH_REMATCH[1] * 60 + 10#${BASH_REMATCH[2]} ))
  elif [[ "$d" =~ ^([0-9]+)h$ ]];                     then echo $(( BASH_REMATCH[1] * 60 ))
  elif [[ "$d" =~ ^([0-9]+):([0-9]{2})$ ]];           then echo $(( BASH_REMATCH[1] * 60 + 10#${BASH_REMATCH[2]} ))
  elif [[ "$d" =~ ^([0-9]+)(min|m)?$ ]];              then echo $(( BASH_REMATCH[1] ))
  else return 1
  fi
}

# Separa as opções dos demais argumentos.
HA=0
DUR=""
ARGS=()
while [[ $# -gt 0 ]]; do
  case "$1" in
    --ha)
      [[ $# -ge 2 && "$2" =~ ^[0-9]+$ ]] || erro "--ha precisa de um número de minutos"
      HA="$2"; shift 2 ;;
    --duracao)
      [[ $# -ge 2 ]] || erro "--duracao precisa de um tempo (ex.: 30min, 1h, 1:30)"
      DUR=$(duracao_em_minutos "$2") || erro "duração inválida: '$2' (use 2h30, 2h, 1:45, 90min ou 90)"
      [[ "$DUR" -gt 0 ]] || erro "a duração precisa ser maior que zero"
      shift 2 ;;
    *) ARGS+=("$1"); shift ;;
  esac
done
set -- "${ARGS[@]+"${ARGS[@]}"}"

# Os valores entram como variáveis do psql (:'x'), nunca colados no SQL.
psql_db() {
  docker exec -i db psql -X -q -v ON_ERROR_STOP=1 -U "$POSTGRES_USER" -d "$POSTGRES_DB" "$@"
}
# Só o texto do resultado, sem cabeçalho nem bordas.
psql_msg() { psql_db -t -A "$@"; }

# "Em andamento": sem fim registrado, ou com fim previsto ainda no futuro.

case "${1:-}" in
  abrir)
    # Recusa sobreposição com outra ventilação.
    CONFLITO=$(psql_msg -v ha="$HA" -v dur="${DUR:-0}" <<'SQL'
WITH nova AS (
  SELECT now() - make_interval(mins => :ha) AS ini,
         CASE WHEN :dur > 0 THEN now() - make_interval(mins => :ha) + make_interval(mins => :dur)
              ELSE 'infinity'::timestamptz END AS fim
)
SELECT to_char(v.started_at AT TIME ZONE 'America/Sao_Paulo', 'DD/MM HH24:MI')
       || coalesce(' a ' || to_char(v.ended_at AT TIME ZONE 'America/Sao_Paulo', 'DD/MM HH24:MI'), ' (sem fim)')
FROM ventilation_events v, nova
WHERE v.started_at < nova.fim AND coalesce(v.ended_at, 'infinity') > nova.ini
ORDER BY v.started_at LIMIT 1;
SQL
)
    [[ -z "$CONFLITO" ]] || erro "Sobrepõe outra ventilação ($CONFLITO). Use 'fechar' ou 'cancelar' antes."
    psql_msg -v obs="${2:-}" -v ha="$HA" -v dur="${DUR:-0}" <<'SQL'
WITH i AS (
  INSERT INTO ventilation_events (started_at, ended_at, notes)
  VALUES (now() - make_interval(mins => :ha),
          CASE WHEN :dur > 0 THEN now() - make_interval(mins => :ha) + make_interval(mins => :dur) END,
          NULLIF(:'obs', ''))
  RETURNING started_at, ended_at
)
SELECT 'Ventilação iniciada às ' || to_char(started_at AT TIME ZONE 'America/Sao_Paulo', 'HH24:MI')
       || coalesce(', fechamento previsto às ' || to_char(ended_at AT TIME ZONE 'America/Sao_Paulo', 'HH24:MI')
                   || ' (duração ' || to_char(ended_at - started_at, 'FMHH24"h"MI') || ')',
                   ' (sem duração: rode "fechar" ao fechar a janela)')
FROM i;
SQL
    ;;
  fechar)
    psql_msg -v obs="${2:-}" -v ha="$HA" <<'SQL'
WITH alvo AS (
  SELECT id FROM ventilation_events WHERE ended_at IS NULL OR ended_at > now()
  ORDER BY started_at DESC LIMIT 1
), f AS (
  UPDATE ventilation_events v
  SET ended_at = greatest(now() - make_interval(mins => :ha), v.started_at + interval '1 second'),
      notes = CASE WHEN :'obs' = '' THEN v.notes ELSE concat_ws(' | ', v.notes, :'obs') END
  FROM alvo WHERE v.id = alvo.id
  RETURNING v.started_at, v.ended_at
)
SELECT CASE WHEN count(*) = 0 THEN 'Nenhuma ventilação em andamento.'
       ELSE 'Ventilação encerrada, duração ' || to_char(max(ended_at - started_at), 'FMHH24"h"MI"min"') END
FROM f;
SQL
    ;;
  cancelar)
    psql_msg <<'SQL'
WITH c AS (DELETE FROM ventilation_events WHERE ended_at IS NULL OR ended_at > now() RETURNING id)
SELECT CASE WHEN count(*) = 0 THEN 'Nenhuma ventilação em andamento.'
       ELSE 'Ventilação em andamento apagada.' END FROM c;
SQL
    ;;
  lista)
    N="${2:-10}"; [[ "$N" =~ ^[0-9]+$ ]] || uso
    psql_db -v n="$N" <<'SQL'
SELECT id,
       to_char(started_at AT TIME ZONE 'America/Sao_Paulo', 'DD/MM HH24:MI') AS inicio,
       CASE WHEN ended_at IS NULL THEN 'em andamento'
            WHEN ended_at > now() THEN to_char(ended_at AT TIME ZONE 'America/Sao_Paulo', 'DD/MM HH24:MI') || ' (previsto)'
            ELSE to_char(ended_at AT TIME ZONE 'America/Sao_Paulo', 'DD/MM HH24:MI') END AS fim,
       to_char(coalesce(ended_at, now()) - started_at, 'FMHH24"h"MI') AS duracao,
       coalesce(notes, '') AS observacao
FROM ventilation_events ORDER BY started_at DESC LIMIT :n;
SQL
    ;;
  *) uso ;;
esac
