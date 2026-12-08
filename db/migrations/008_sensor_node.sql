-- Nó sensor como entidade própria, e o modo de envio separado do id.
--
-- Antes, o device_id misturava o nó e o modo de envio (esp32-E6E65C-deadband).
-- Agora:
--   - sensor_node: um registro por nó (ESP32), cadastrado automaticamente pelo
--     backend na primeira mensagem; descrição, local e observação são opcionais;
--   - readings.node_id (chave estrangeira para sensor_node) + readings.stream
--     ("bruto", "deadband" ou "sdt"): o experimento do TCC compara os três modos
--     de envio do mesmo nó;
--   - device_status.node_id e alerts.node_id (chave estrangeira; null nos envios
--     de teste de alerta).
-- O tópico MQTT não muda (<prefixo>/<nó>[-deadband|-sdt]/state): o backend
-- separa o sufixo ao gravar.
--
-- Funciona num banco vazio (primeira inicialização, depois do 001 ao 007) e num
-- banco com dados: converte o device_id antigo sem apagar nenhuma leitura.

BEGIN;

CREATE TABLE sensor_node (
    node_id     text        PRIMARY KEY,   -- ex.: esp32-E6E65C (sem o sufixo do modo)
    first_seen  timestamptz NOT NULL DEFAULT now(),
    description text,                      -- opcionais, preenchidos à mão
    location    text,
    notes       text
);

-- readings: device_id -> node_id + stream
ALTER TABLE readings ADD COLUMN node_id text, ADD COLUMN stream text;
UPDATE readings SET
    node_id = CASE WHEN device_id LIKE '%-deadband' THEN left(device_id, -length('-deadband'))
                   WHEN device_id LIKE '%-sdt' THEN left(device_id, -length('-sdt'))
                   ELSE device_id END,
    stream  = CASE WHEN device_id LIKE '%-deadband' THEN 'deadband'
                   WHEN device_id LIKE '%-sdt' THEN 'sdt'
                   ELSE 'bruto' END;

ALTER TABLE device_status RENAME COLUMN device_id TO node_id;
ALTER TABLE alerts RENAME COLUMN device_id TO node_id;
ALTER TABLE alerts ALTER COLUMN node_id DROP NOT NULL;
UPDATE alerts SET node_id = NULL WHERE node_id = '-';   -- envios de teste

-- Nós que já aparecem nos dados (primeira vez visto = registro mais antigo).
INSERT INTO sensor_node (node_id, first_seen)
SELECT node_id, min(time) FROM (
    SELECT node_id, time FROM readings
    UNION ALL SELECT node_id, time FROM device_status
    UNION ALL SELECT node_id, time FROM alerts WHERE node_id IS NOT NULL
) t
GROUP BY node_id;

ALTER TABLE readings
    ALTER COLUMN node_id SET NOT NULL,
    ALTER COLUMN stream SET NOT NULL,
    ADD CONSTRAINT readings_stream_check CHECK (stream IN ('bruto', 'deadband', 'sdt')),
    ADD CONSTRAINT readings_node_fk FOREIGN KEY (node_id) REFERENCES sensor_node (node_id);
DROP INDEX readings_device_time_idx;
CREATE INDEX readings_node_stream_time_idx ON readings (node_id, stream, time DESC);
ALTER TABLE readings DROP COLUMN device_id;

ALTER TABLE device_status
    ADD CONSTRAINT device_status_node_fk FOREIGN KEY (node_id) REFERENCES sensor_node (node_id);
ALTER INDEX device_status_device_time_idx RENAME TO device_status_node_time_idx;

ALTER TABLE alerts
    ADD CONSTRAINT alerts_node_fk FOREIGN KEY (node_id) REFERENCES sensor_node (node_id);

COMMIT;
