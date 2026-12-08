-- Consultas de leitura para inspecionar as tabelas (Azure ou local).
-- Horários em BRT. Rode no DBeaver ou com psql. Nenhuma consulta altera dados.

-- 1. Visão geral: linhas e tamanho de cada tabela
SELECT 'readings' AS tabela, count(*) AS linhas,
       pg_size_pretty(hypertable_size('readings')) AS tamanho FROM readings
UNION ALL SELECT 'device_status', count(*), pg_size_pretty(pg_total_relation_size('device_status')) FROM device_status
UNION ALL SELECT 'alerts', count(*), pg_size_pretty(pg_total_relation_size('alerts')) FROM alerts
UNION ALL SELECT 'print_events', count(*), pg_size_pretty(pg_total_relation_size('print_events')) FROM print_events
UNION ALL SELECT 'ventilation_events', count(*), pg_size_pretty(pg_total_relation_size('ventilation_events')) FROM ventilation_events
UNION ALL SELECT 'sensor_node', count(*), pg_size_pretty(pg_total_relation_size('sensor_node')) FROM sensor_node;

-- 2. Últimas 20 leituras brutas
SELECT time AT TIME ZONE 'America/Sao_Paulo' AS hora, node_id,
       pm1, pm25, pm10, count_03um, hcho, voc_index, nox_index,
       round(temperature::numeric, 1) AS temp, round(humidity::numeric, 1) AS umid, rssi
FROM readings
WHERE stream = 'bruto'
ORDER BY time DESC
LIMIT 20;

-- 3. Mensagens por modo de envio (total, últimas 24 h e última chegada)
SELECT stream, count(*) AS total,
       count(*) FILTER (WHERE time > now() - interval '24 hours') AS ultimas_24h,
       max(time) AT TIME ZONE 'America/Sao_Paulo' AS ultima
FROM readings
GROUP BY stream
ORDER BY stream;

-- 4. Leituras por hora nas últimas 24 h (lacunas aparecem como horas com menos linhas)
SELECT time_bucket('1 hour', time) AT TIME ZONE 'America/Sao_Paulo' AS hora,
       count(*) FILTER (WHERE stream = 'bruto')    AS bruto,
       count(*) FILTER (WHERE stream = 'deadband') AS deadband,
       count(*) FILTER (WHERE stream = 'sdt')      AS sdt,
       count(*) FILTER (WHERE stream = 'bruto' AND pm25 IS NULL) AS bruto_sem_pms
FROM readings
WHERE time > now() - interval '24 hours'
GROUP BY 1
ORDER BY 1 DESC;

-- 5. Médias de 5 min na última hora (stream bruto)
SELECT time_bucket('5 minutes', time) AT TIME ZONE 'America/Sao_Paulo' AS janela,
       round(avg(pm25), 1) AS pm25, round(avg(count_03um)) AS count_03um,
       round(avg(hcho)::numeric, 1) AS hcho, round(avg(voc_index)) AS voc,
       round(avg(temperature)::numeric, 1) AS temp, round(avg(humidity)::numeric, 1) AS umid
FROM readings
WHERE stream = 'bruto' AND time > now() - interval '1 hour'
GROUP BY 1
ORDER BY 1 DESC;

-- 6. Payload JSON completo da última mensagem de cada modo
SELECT DISTINCT ON (stream) stream, time AT TIME ZONE 'America/Sao_Paulo' AS hora,
       jsonb_pretty(payload) AS payload
FROM readings
ORDER BY stream, time DESC;

-- 7. Status do dispositivo (online/offline), mais recentes primeiro
SELECT time AT TIME ZONE 'America/Sao_Paulo' AS hora, node_id, status
FROM device_status
ORDER BY time DESC
LIMIT 30;

-- 8. Alertas
SELECT id, time AT TIME ZONE 'America/Sao_Paulo' AS hora, node_id, rule, state,
       value, threshold, sent, message
FROM alerts
ORDER BY time DESC
LIMIT 30;

-- 9. Impressões e duração (min)
SELECT id, started_at AT TIME ZONE 'America/Sao_Paulo' AS inicio,
       ended_at AT TIME ZONE 'America/Sao_Paulo' AS fim,
       round(extract(epoch FROM ended_at - started_at) / 60) AS duracao_min,
       filament, notes
FROM print_events
ORDER BY started_at DESC;

-- 10. Ventilações e duração (min)
SELECT id, started_at AT TIME ZONE 'America/Sao_Paulo' AS inicio,
       ended_at AT TIME ZONE 'America/Sao_Paulo' AS fim,
       round(extract(epoch FROM ended_at - started_at) / 60) AS duracao_min,
       notes
FROM ventilation_events
ORDER BY started_at DESC;

-- 11. Nós cadastrados
SELECT * FROM sensor_node;

-- 12. Chunks do TimescaleDB (partições da readings por intervalo de tempo)
SELECT chunk_name,
       range_start AT TIME ZONE 'America/Sao_Paulo' AS inicio,
       range_end   AT TIME ZONE 'America/Sao_Paulo' AS fim,
       is_compressed
FROM timescaledb_information.chunks
WHERE hypertable_name = 'readings'
ORDER BY range_start DESC;
