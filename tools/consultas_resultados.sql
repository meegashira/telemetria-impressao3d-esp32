-- Consultas dos Resultados da monografia (Capítulo 6, comparação dos modos).
-- Somente leitura. Métricas sobre as mensagens GRAVADAS de cada modo (o que o nó enviou
-- de fato). Detecção das impressões e efeito nos sensores ficam com o programa de análise
-- (tools/simular.sh), porque o banco não guarda o motivo do envio (mudança ou heartbeat).
--
-- Uso (psql), com o período em horário de Brasília e o prefixo dos tópicos do .env:
--   psql -v de='2026-11-30 00:00' -v ate='2026-12-04 00:00' -v prefixo="$MQTT_TOPIC_PREFIX" \
--        -v margem_min=10 -f tools/consultas_resultados.sql
--
-- Alinhamento: as séries são alinhadas pelo relógio do nó (uptime_s), como no programa de
-- análise, porque o horário de chegada varia com a rede. Por isso a consulta 0 confere que
-- não houve reinício no período (uptime_s só cresce).

\set ON_ERROR_STOP 1
BEGIN READ ONLY;
SET TIME ZONE 'America/Sao_Paulo';

-- 0. Conferência: reinícios no período, por modo (deve ser 0 para as consultas 3 e 4).
SELECT stream, count(*) FILTER (WHERE uptime_s < anterior) AS reinicios
FROM (SELECT stream, uptime_s, lag(uptime_s) OVER (PARTITION BY stream ORDER BY time) AS anterior
      FROM readings
      WHERE time >= :'de'::timestamptz AND time < :'ate'::timestamptz) x
GROUP BY stream ORDER BY stream;

-- 1. Mensagens por modo e em porcentagem do bruto.
SELECT stream, count(*) AS mensagens,
       round(100.0 * count(*) / sum(count(*) FILTER (WHERE stream = 'bruto')) OVER (), 2) AS pct_bruto
FROM readings
WHERE time >= :'de'::timestamptz AND time < :'ate'::timestamptz
GROUP BY stream ORDER BY stream;

-- 2. Bytes por modo: payload JSON remontado no mesmo formato do firmware
--    (core/payload.cpp: inteiros, temperatura e umidade com 1 casa, HCHO com 3, null sem
--    leitura, age_ms só quando > 0) e pacote MQTT PUBLISH QoS 0
--    (1 + bytes do comprimento restante + 2 + tópico + payload), com o tópico
--    <prefixo>/<id>[-deadband|-sdt]/state.
WITH p AS (
  SELECT stream, node_id,
    '{' ||
    CASE WHEN pm25 IS NULL THEN
      '"pm1":null,"pm25":null,"pm10":null,"count_03um":null,"temperature":null,"humidity":null,"hcho":null,"iqar":null'
    ELSE
      '"pm1":' || pm1 || ',"pm25":' || pm25 || ',"pm10":' || pm10 || ',"count_03um":' || count_03um ||
      ',"temperature":' || to_char(temperature, 'FM9990.0') || ',"humidity":' || to_char(humidity, 'FM9990.0') ||
      ',"hcho":' || to_char(hcho, 'FM9990.000') || ',"iqar":' || iqar
    END ||
    ',"voc_index":' || coalesce(voc_index::text, 'null') || ',"nox_index":' || coalesce(nox_index::text, 'null') ||
    ',"sraw_voc":' || coalesce(sraw_voc::text, 'null') || ',"sraw_nox":' || coalesce(sraw_nox::text, 'null') ||
    ',"uptime_s":' || uptime_s || ',"rssi":' || rssi ||
    CASE WHEN (payload->>'age_ms')::bigint > 0 THEN ',"age_ms":' || (payload->>'age_ms') ELSE '' END ||
    '}' AS json
  FROM readings
  WHERE time >= :'de'::timestamptz AND time < :'ate'::timestamptz
), t AS (
  SELECT stream, octet_length(json) AS payload_b,
         octet_length(:'prefixo' || '/' || node_id ||
                      CASE stream WHEN 'bruto' THEN '' ELSE '-' || stream END || '/state') AS topico_b
  FROM p
), m AS (
  SELECT stream, payload_b,
         1 + CASE WHEN 2 + topico_b + payload_b < 128 THEN 1 ELSE 2 END + 2 + topico_b + payload_b AS mqtt_b
  FROM t
)
SELECT stream, sum(payload_b) AS bytes_payload, sum(mqtt_b) AS bytes_mqtt,
       round(100.0 * sum(payload_b) / sum(sum(payload_b) FILTER (WHERE stream = 'bruto')) OVER (), 2) AS pct_payload,
       round(100.0 * sum(mqtt_b) / sum(sum(mqtt_b) FILTER (WHERE stream = 'bruto')) OVER (), 2) AS pct_mqtt
FROM m GROUP BY stream ORDER BY stream;

-- 3. Fidelidade: erro entre a série que o receptor reconstrói e a leitura bruta, em cada
--    amostra bruta. Deadband: vale o último valor recebido. SDT: interpolação linear entre
--    os pontos recebidos (amostras depois do último ponto ficam de fora). Amostras sem
--    leitura do sensor, ou antes do primeiro ponto do modo, ficam de fora.
WITH longo AS (
  SELECT stream, uptime_s AS u, s.sinal, s.v
  FROM readings,
       LATERAL (VALUES ('pm25', pm25::numeric), ('hcho', hcho::numeric), ('voc_index', voc_index::numeric)) s(sinal, v)
  WHERE time >= :'de'::timestamptz AND time < :'ate'::timestamptz AND s.v IS NOT NULL
), modos AS (
  -- cada amostra bruta, junto com os pontos de cada modo de borda
  SELECT m.modo, l.sinal, l.u, l.v, (l.stream <> 'bruto') AS ponto
  FROM (VALUES ('deadband'), ('sdt')) m(modo)
  JOIN longo l ON l.stream IN ('bruto', m.modo)
), g AS (
  SELECT *,
    count(*) FILTER (WHERE ponto) OVER (PARTITION BY modo, sinal ORDER BY u, ponto DESC) AS ga,
    count(*) FILTER (WHERE ponto) OVER (PARTITION BY modo, sinal ORDER BY u DESC, ponto DESC) AS gd
  FROM modos
), viz AS (
  SELECT modo, sinal, u, v, ponto,
    first_value(u) OVER (PARTITION BY modo, sinal, ga ORDER BY u, ponto DESC) AS u_ant,
    first_value(v) OVER (PARTITION BY modo, sinal, ga ORDER BY u, ponto DESC) AS v_ant,
    first_value(u) OVER (PARTITION BY modo, sinal, gd ORDER BY u DESC, ponto DESC) AS u_prox,
    first_value(v) OVER (PARTITION BY modo, sinal, gd ORDER BY u DESC, ponto DESC) AS v_prox,
    ga, gd
  FROM g
), erro AS (
  SELECT modo, sinal,
    abs(v - CASE
          WHEN modo = 'deadband' THEN v_ant
          WHEN u_prox = u_ant THEN v_ant
          ELSE v_ant + (v_prox - v_ant) * (u - u_ant) / (u_prox - u_ant)
        END) AS e
  FROM viz
  WHERE NOT ponto AND ga > 0 AND (modo = 'deadband' OR gd > 0)
)
SELECT modo, sinal, count(*) AS amostras, round(avg(e), 4) AS erro_medio, round(max(e), 4) AS erro_max
FROM erro GROUP BY modo, sinal ORDER BY modo, sinal;

-- 4. Perda de pico de PM2,5 por impressão: pico bruto entre o início e o fim + margem,
--    menos o maior valor que o receptor viu nesse intervalo (pontos recebidos no intervalo
--    e o último recebido antes dele, que continua valendo). SDT: horário da amostra
--    (o banco já grava recebimento - age_ms).
WITH imp AS (
  SELECT id, started_at AS ini, ended_at + make_interval(mins => :margem_min) AS fim
  FROM print_events
  WHERE started_at >= :'de'::timestamptz AND started_at < :'ate'::timestamptz AND ended_at IS NOT NULL
)
SELECT i.id, m.modo,
  (SELECT max(pm25) FROM readings WHERE stream = 'bruto' AND time BETWEEN i.ini AND i.fim) AS pico_bruto,
  greatest(
    (SELECT max(pm25) FROM readings WHERE stream = m.modo AND time BETWEEN i.ini AND i.fim),
    (SELECT pm25 FROM readings WHERE stream = m.modo AND time < i.ini AND pm25 IS NOT NULL ORDER BY time DESC LIMIT 1)
  ) AS pico_recebido
FROM imp i CROSS JOIN (VALUES ('deadband'), ('sdt')) m(modo)
ORDER BY i.id, m.modo;

-- 5. Atraso médio: idade da amostra enviada (só o SDT envia a amostra anterior).
SELECT stream, round(avg(coalesce((payload->>'age_ms')::numeric, 0)) / 1000, 2) AS atraso_medio_s
FROM readings
WHERE time >= :'de'::timestamptz AND time < :'ate'::timestamptz AND stream <> 'bruto'
GROUP BY stream ORDER BY stream;

ROLLBACK;
