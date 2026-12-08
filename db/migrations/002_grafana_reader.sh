#!/bin/sh
# Cria o usuário somente leitura usado pelo Grafana.
#
# É um .sh (e não .sql) porque a senha vem da variável GRAFANA_DB_PASSWORD do
# .env. Executado pelo contêiner do banco na primeira inicialização, depois do
# 001_schema.sql. Num banco já existente, rode à mão (ver db/README.md).
set -eu

psql -v ON_ERROR_STOP=1 --username "$POSTGRES_USER" --dbname "$POSTGRES_DB" \
     -v db="$POSTGRES_DB" -v pw="$GRAFANA_DB_PASSWORD" <<'SQL'
CREATE ROLE grafana_reader LOGIN PASSWORD :'pw';
GRANT CONNECT ON DATABASE :"db" TO grafana_reader;
GRANT USAGE ON SCHEMA public TO grafana_reader;
GRANT SELECT ON ALL TABLES IN SCHEMA public TO grafana_reader;
-- tabelas criadas depois (pelo mesmo usuário dono) também ficam legíveis
ALTER DEFAULT PRIVILEGES IN SCHEMA public GRANT SELECT ON TABLES TO grafana_reader;
SQL
