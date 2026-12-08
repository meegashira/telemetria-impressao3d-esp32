#!/bin/sh
# Cria o usuário que só grava nas tabelas de eventos, usado pela fonte de dados
# "Eventos (escrita)" do Grafana (formulários de registro de impressões e
# ventilações). Não lê nem grava as leituras (readings, device_status).
#
# É um .sh (e não .sql) porque a senha vem da variável EVENTOS_DB_PASSWORD do
# .env. Executado pelo contêiner do banco na primeira inicialização, depois do
# 005. Num banco já existente, rode à mão (ver db/README.md).
set -eu

psql -v ON_ERROR_STOP=1 --username "$POSTGRES_USER" --dbname "$POSTGRES_DB" \
     -v db="$POSTGRES_DB" -v pw="$EVENTOS_DB_PASSWORD" <<'SQL'
CREATE ROLE eventos_writer LOGIN PASSWORD :'pw';
GRANT CONNECT ON DATABASE :"db" TO eventos_writer;
GRANT USAGE ON SCHEMA public TO eventos_writer;
GRANT SELECT, INSERT, UPDATE, DELETE ON print_events, ventilation_events TO eventos_writer;
GRANT USAGE ON SEQUENCE print_events_id_seq, ventilation_events_id_seq TO eventos_writer;
SQL
