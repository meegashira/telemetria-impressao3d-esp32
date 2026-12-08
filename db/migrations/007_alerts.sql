-- Alertas gerados pelo backend (backend/src/telemetria/alerts.py): um registro
-- a cada transição de uma regra (entrada em "alerta" e volta ao "normal") e os
-- envios de teste ("teste"). Com ALERTAS_ENVIAR=sim, cada evento é enviado por
-- e-mail, e sent indica se o envio funcionou. Aparecem como anotação no Grafana.

CREATE TABLE alerts (
    id        serial           PRIMARY KEY,
    time      timestamptz      NOT NULL,
    device_id text             NOT NULL,
    rule      text             NOT NULL,   -- hcho_30min, hcho_pico, pm25_5min, no_offline, teste
    state     text             NOT NULL CHECK (state IN ('alerta', 'normal', 'teste')),
    value     double precision,            -- valor que disparou (null nas regras sem valor)
    threshold double precision,
    message   text             NOT NULL,   -- texto da mensagem enviada
    sent      boolean          NOT NULL DEFAULT false
);

CREATE INDEX alerts_time_idx ON alerts (time);
