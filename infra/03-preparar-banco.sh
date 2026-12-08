#!/usr/bin/env bash
# Passo 3: cria o esquema no banco do Azure (db/migrations 001 a 008, na
# ordem), igual ao que o contêiner local faz num volume vazio.
#
#   ./infra/03-preparar-banco.sh
#
# Roda a partir do PC, usando o psql do contêiner local "db" (precisa estar
# rodando: docker compose up -d db). As migrações já estão montadas nele em
# /docker-entrypoint-initdb.d. Os .sh (usuários grafana_reader e
# eventos_writer) usam as mesmas senhas do .env.
#
# Recusa rodar se o esquema já existir (não reaplica migrações).
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/comum.sh"
precisa AZ_PG_SERVIDOR AZ_PG_SENHA POSTGRES_USER POSTGRES_DB GRAFANA_DB_PASSWORD EVENTOS_DB_PASSWORD

passo "Conectando em $PG_HOST"
psql_azure -tAc "SELECT 'conectado: ' || version()"

if [[ "$(psql_azure -tAc "SELECT to_regclass('public.readings') IS NOT NULL")" == "t" ]]; then
  erro "o esquema já existe no Azure (tabela readings); nada foi alterado"
fi

for f in $(docker exec db sh -c 'ls /docker-entrypoint-initdb.d/' | sort); do
  passo "$f"
  case "$f" in
    *.sql) psql_azure -q -f "/docker-entrypoint-initdb.d/$f" ;;
    *.sh)
      # Os .sh chamam "psql --username $POSTGRES_USER --dbname $POSTGRES_DB";
      # PGHOST/PGPASSWORD/PGSSLMODE os levam ao Azure.
      PGPASSWORD="$AZ_PG_SENHA" docker exec -i \
        -e PGPASSWORD -e PGHOST="$PG_HOST" -e PGSSLMODE="$PG_SSLMODE_AZ" \
        -e POSTGRES_USER="$POSTGRES_USER" -e POSTGRES_DB="$POSTGRES_DB" \
        -e GRAFANA_DB_PASSWORD -e EVENTOS_DB_PASSWORD \
        db sh "/docker-entrypoint-initdb.d/$f" ;;
    *) echo "(ignorado)" ;;
  esac
done

passo "Conferência"
psql_azure -c "SELECT extname, extversion FROM pg_extension WHERE extname = 'timescaledb'" \
           -c "SELECT hypertable_name FROM timescaledb_information.hypertables" \
           -c "SELECT rolname FROM pg_roles WHERE rolname IN ('grafana_reader', 'eventos_writer') ORDER BY 1"

echo
echo "Esquema criado. Próximo passo: ./infra/04-enviar-e-subir.sh"
