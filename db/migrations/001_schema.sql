-- Esquema inicial do banco de telemetria (PostgreSQL 16 + TimescaleDB).
--
-- Executado automaticamente pelo contêiner do banco na primeira inicialização
-- (pasta montada em /docker-entrypoint-initdb.d). Usa apenas recursos da edição
-- Apache-2 do TimescaleDB (hypertable, time_bucket), que é a oferecida pelo
-- Azure Database for PostgreSQL Flexible Server.

CREATE EXTENSION IF NOT EXISTS timescaledb;

-- Leituras publicadas pelo nó sensor no tópico <prefixo>/<id>/state.
-- Os campos seguem o payload documentado em README.md. O JSON recebido é
-- guardado inteiro em "payload", para não perder campos novos do firmware.
CREATE TABLE readings (
    time        timestamptz NOT NULL,  -- horário de recebimento no backend (UTC)
    device_id   text        NOT NULL,
    pm1         integer,               -- µg/m³, condição atmosférica
    pm25        integer,
    pm10        integer,
    count_03um  integer,               -- partículas > 0,3 µm em 0,1 L
    temperature real,                  -- °C
    humidity    real,                  -- % UR
    hcho        real,                  -- mg/m³
    iqar        integer,               -- IQAr instantâneo (indicativo)
    voc_index   integer,
    nox_index   integer,
    sraw_voc    integer,
    sraw_nox    integer,
    uptime_s    bigint,
    rssi        integer,               -- dBm
    payload     jsonb       NOT NULL
);

SELECT create_hypertable('readings', 'time');
CREATE INDEX readings_device_time_idx ON readings (device_id, time DESC);

-- Mudanças de estado do nó (tópico <prefixo>/<id>/status): "online" ao
-- conectar e "offline" pelo LWT quando a conexão cai.
CREATE TABLE device_status (
    time      timestamptz NOT NULL,
    device_id text        NOT NULL,
    status    text        NOT NULL CHECK (status IN ('online', 'offline'))
);

CREATE INDEX device_status_device_time_idx ON device_status (device_id, time DESC);
