#!/usr/bin/env bash
# Registra as impressões na tabela print_events.
#
#   tools/impressao.sh inicio <filamento> [observação] [--duracao TEMPO] [--ha MIN]
#   tools/impressao.sh fim [observação] [--ha MIN]
#   tools/impressao.sh cancelar          # apaga a impressão em andamento
#   tools/impressao.sh lista [N]         # últimas N impressões (padrão 10)
#
# --duracao TEMPO  tempo de impressão informado pelo fatiador: o fim já fica
#                  registrado e não é preciso rodar "fim". Formatos: 2h30, 2h,
#                  1:45, 90min ou 90 (minutos).
# --ha MIN         registra o horário de MIN minutos atrás (esqueceu de marcar).
# "fim" encerra a impressão em andamento agora (ou --ha MIN atrás), mesmo que
# ela tenha duração prevista: use quando a impressão parar antes (falha).
#
# Exemplos:
#   tools/impressao.sh inicio PETG "suporte do sensor" --duracao 2h15
#   tools/impressao.sh inicio PLA --duracao 45min --ha 10
#   tools/impressao.sh fim "descolou da mesa"
set -euo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
set -a; . "$SRC_DIR/.env"; set +a

uso() { sed -n '2,23p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 1; }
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
      [[ $# -ge 2 ]] || erro "--duracao precisa de um tempo (ex.: 2h30, 1:45, 90min)"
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
  inicio)
    [[ $# -ge 2 ]] || uso
    # Recusa sobreposição com outra impressão (há uma impressora só).
    CONFLITO=$(psql_msg -v ha="$HA" -v dur="${DUR:-0}" <<'SQL'
WITH nova AS (
  SELECT now() - make_interval(mins => :ha) AS ini,
         CASE WHEN :dur > 0 THEN now() - make_interval(mins => :ha) + make_interval(mins => :dur)
              ELSE 'infinity'::timestamptz END AS fim
)
SELECT p.filament || ' de ' || to_char(p.started_at AT TIME ZONE 'America/Sao_Paulo', 'DD/MM HH24:MI')
       || coalesce(' a ' || to_char(p.ended_at AT TIME ZONE 'America/Sao_Paulo', 'DD/MM HH24:MI'), ' (sem fim)')
FROM print_events p, nova
WHERE p.started_at < nova.fim AND coalesce(p.ended_at, 'infinity') > nova.ini
ORDER BY p.started_at LIMIT 1;
SQL
)
    [[ -z "$CONFLITO" ]] || erro "Sobrepõe outra impressão ($CONFLITO). Use 'fim' ou 'cancelar' antes."
    psql_msg -v fil="$2" -v obs="${3:-}" -v ha="$HA" -v dur="${DUR:-0}" <<'SQL'
WITH i AS (
  INSERT INTO print_events (started_at, ended_at, filament, notes)
  VALUES (now() - make_interval(mins => :ha),
          CASE WHEN :dur > 0 THEN now() - make_interval(mins => :ha) + make_interval(mins => :dur) END,
          :'fil', NULLIF(:'obs', ''))
  RETURNING filament, started_at, ended_at
)
SELECT 'Impressão iniciada: ' || filament || ' às ' || to_char(started_at AT TIME ZONE 'America/Sao_Paulo', 'HH24:MI')
       || coalesce(', término previsto às ' || to_char(ended_at AT TIME ZONE 'America/Sao_Paulo', 'HH24:MI')
                   || ' (duração ' || to_char(ended_at - started_at, 'FMHH24"h"MI') || ')',
                   ' (sem duração: rode "fim" ao terminar)')
FROM i;
SQL
    ;;
  fim)
    psql_msg -v obs="${2:-}" -v ha="$HA" <<'SQL'
WITH alvo AS (
  SELECT id FROM print_events WHERE ended_at IS NULL OR ended_at > now()
  ORDER BY started_at DESC LIMIT 1
), f AS (
  UPDATE print_events p
  SET ended_at = greatest(now() - make_interval(mins => :ha), p.started_at + interval '1 second'),
      notes = CASE WHEN :'obs' = '' THEN p.notes ELSE concat_ws(' | ', p.notes, :'obs') END
  FROM alvo WHERE p.id = alvo.id
  RETURNING p.filament, p.started_at, p.ended_at
)
SELECT CASE WHEN count(*) = 0 THEN 'Nenhuma impressão em andamento.'
       ELSE 'Impressão encerrada: ' || min(filament) || ', duração '
            || to_char(max(ended_at - started_at), 'FMHH24"h"MI"min"') END
FROM f;
SQL
    ;;
  cancelar)
    psql_msg <<'SQL'
WITH c AS (DELETE FROM print_events WHERE ended_at IS NULL OR ended_at > now() RETURNING filament)
SELECT CASE WHEN count(*) = 0 THEN 'Nenhuma impressão em andamento.'
       ELSE 'Impressão em andamento apagada (' || min(filament) || ').' END FROM c;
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
       filament AS filamento, coalesce(notes, '') AS observacao
FROM print_events ORDER BY started_at DESC LIMIT :n;
SQL
    ;;
  *) uso ;;
esac
