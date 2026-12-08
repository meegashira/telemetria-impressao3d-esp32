# Banco de dados (PostgreSQL + TimescaleDB)

Imagem local: `timescale/timescaledb:2.17.2-pg16` (PostgreSQL 16; não usar a 17,
que tem incompatibilidade conhecida com o TimescaleDB no Azure Flexible Server).

## Migrações

`migrations/` é montada em `/docker-entrypoint-initdb.d` e executada **só na
primeira inicialização**, com o volume do banco vazio. Para aplicar uma mudança
de esquema no ambiente local, apague o volume (os dados se perdem):

```bash
docker compose down -v && docker compose up -d
```

| Arquivo | Conteúdo |
|---|---|
| `001_schema.sql` | extensão TimescaleDB; hypertable `readings` (leituras do tópico `state`) e tabela `device_status` (tópico `status`) |
| `002_grafana_reader.sh` | usuário somente leitura `grafana_reader`, com a senha `GRAFANA_DB_PASSWORD` do `.env` |
| `003_print_events.sql` | tabela `print_events` (início, fim, filamento e observação de cada impressão); no máximo uma em andamento |
| `004_ventilation_events.sql` | tabela `ventilation_events` (início, fim e observação de cada ventilação, janela aberta); no máximo uma em andamento; pode coincidir com uma impressão |
| `005_events_no_overlap.sql` | impressões não se sobrepõem entre si, nem ventilações entre si (restrição `EXCLUDE` sobre o intervalo início–fim; sem fim = até o infinito). Vale para os scripts e os formulários do Grafana |
| `006_eventos_writer.sh` | usuário `eventos_writer`, com a senha `EVENTOS_DB_PASSWORD` do `.env`: lê e grava só `print_events` e `ventilation_events` (formulários do Grafana) |
| `007_alerts.sql` | tabela `alerts`: cada transição de uma regra de alerta do backend (alerta/normal) e os envios de teste; valor, limiar, texto da mensagem e se foi enviada |
| `008_sensor_node.sql` | tabela `sensor_node` (um registro por ESP32, cadastrado pelo backend na primeira mensagem; descrição, local e observação opcionais) e separação do antigo `device_id` em `node_id` (chave estrangeira) + `stream` (`bruto`, `deadband`, `sdt`) em `readings`; `device_status` e `alerts` passam a usar `node_id`. Converte os dados existentes sem apagar nada |

Para aplicar só o `003` (ou o `004`/`005`/`007`/`008`, trocando o nome do arquivo) num banco que já existe, sem apagar os dados:

```bash
docker exec -i db psql -U telemetria -d telemetria -v ON_ERROR_STOP=1 < db/migrations/003_print_events.sql
```

Para aplicar só o `002`:

```bash
set -a; . ./.env; set +a
docker exec -e GRAFANA_DB_PASSWORD="$GRAFANA_DB_PASSWORD" -i db sh < db/migrations/002_grafana_reader.sh
```

Para aplicar só o `006`, do mesmo jeito:

```bash
set -a; . ./.env; set +a
docker exec -e EVENTOS_DB_PASSWORD="$EVENTOS_DB_PASSWORD" -i db sh < db/migrations/006_eventos_writer.sh
```

O esquema usa só recursos da edição Apache-2 do TimescaleDB (hypertable,
`time_bucket`), que é a oferecida pelo Azure. Compressão e *continuous
aggregates* ficam de fora até confirmar se estão disponíveis lá.

## Consultas úteis

```bash
docker compose exec db psql -U telemetria -d telemetria
```

```sql
-- últimas leituras
SELECT time, node_id, stream, pm25, pm10, hcho, iqar, voc_index FROM readings ORDER BY time DESC LIMIT 10;

-- médias por minuto na última hora
SELECT time_bucket('1 minute', time) AS minuto, avg(pm25) AS pm25, avg(hcho) AS hcho
FROM readings WHERE time > now() - interval '1 hour'
GROUP BY minuto ORDER BY minuto;

-- impressões registradas
SELECT * FROM print_events ORDER BY started_at DESC;

-- ventilações registradas
SELECT * FROM ventilation_events ORDER BY started_at DESC;

-- histórico de conexão
SELECT * FROM device_status ORDER BY time DESC LIMIT 10;
```
