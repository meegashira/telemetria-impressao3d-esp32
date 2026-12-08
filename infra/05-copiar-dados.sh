#!/usr/bin/env bash
# Passo 5 (uma vez): copia os dados do banco do PC para o banco do Azure.
#
#   ./infra/05-copiar-dados.sh
#
# Ordem da migração:
#   1. este script PARA o backend local (o PC deixa de gravar leituras);
#   2. copia todas as tabelas, na ordem das chaves estrangeiras, e confere as
#      contagens;
#   3. depois disso, grave o ESP32 com o broker do Azure (firmware-v2/src/secrets.h).
# As leituras publicadas entre o passo 1 e o 3 se perdem (minutos).
#
# Recusa rodar se o banco do Azure já tiver dados nessas tabelas (por isso não
# registre impressões/ventilações no Grafana do Azure antes de copiar). O banco
# local não é alterado (só o backend local é parado); apague-o só quando
# quiser, depois de conferir o Azure.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/comum.sh"
precisa AZ_PG_SERVIDOR AZ_PG_SENHA POSTGRES_USER POSTGRES_DB

TABELAS=(sensor_node readings device_status alerts print_events ventilation_events)

passo "Conferindo se o Azure está vazio"
for t in "${TABELAS[@]}"; do
  n="$(psql_azure -tAc "SELECT count(*) FROM $t")"
  [[ "$n" == "0" ]] || erro "a tabela $t já tem $n linhas no Azure; nada foi copiado"
done

if [[ -z "${INFRA_TESTE_HOST:-}" ]]; then
  read -r -p "Parar o backend local e copiar os dados para o Azure? [s/N] " resp
  [[ "$resp" == [sS] ]] || erro "cancelado"
  passo "Parando o backend local"
  (cd "$SRC_DIR" && docker compose stop backend)
fi

for t in "${TABELAS[@]}"; do
  passo "$t"
  cols="$(psql_local -tAc "SELECT string_agg(quote_ident(column_name), ',' ORDER BY ordinal_position)
                           FROM information_schema.columns
                           WHERE table_schema = 'public' AND table_name = '$t'")"
  psql_local -c "\\copy (SELECT $cols FROM $t) TO STDOUT" \
    | psql_azure -c "\\copy $t ($cols) FROM STDIN"
  n_local="$(psql_local -tAc "SELECT count(*) FROM $t")"
  n_azure="$(psql_azure -tAc "SELECT count(*) FROM $t")"
  echo "PC: $n_local   Azure: $n_azure"
  [[ "$n_local" == "$n_azure" ]] || erro "contagem diferente em $t"
done

passo "Ajustando as sequências dos ids"
psql_azure -q -tA >/dev/null <<'SQL'
SELECT setval(pg_get_serial_sequence('alerts', 'id'), coalesce(max(id), 0) + 1, false) FROM alerts;
SELECT setval(pg_get_serial_sequence('print_events', 'id'), coalesce(max(id), 0) + 1, false) FROM print_events;
SELECT setval(pg_get_serial_sequence('ventilation_events', 'id'), coalesce(max(id), 0) + 1, false) FROM ventilation_events;
SQL

echo
echo "Dados copiados. Agora grave o ESP32 com:"
echo "  #define MQTT_BROKER_URI \"mqtt://$VM_DOMINIO:1883\""
echo "e confira no Grafana do Azure (https://$VM_DOMINIO) se as leituras novas chegam."
echo "O broker local continua no ar; pare o resto do ambiente do PC quando quiser:"
echo "  docker compose stop mosquitto grafana   # na raiz do repositório"
