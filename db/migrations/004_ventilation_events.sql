-- Registro das ventilações (janela aberta), para separar nos dados a queda de
-- concentração causada pela diluição da causada pelo fim da emissão.
-- Preenchido pelo script tools/ventilacao.sh; aparece como faixas no Grafana.
-- Pode coincidir com uma impressão (tabela separada de print_events).

CREATE TABLE ventilation_events (
    id         serial      PRIMARY KEY,
    started_at timestamptz NOT NULL,
    ended_at   timestamptz,            -- NULL enquanto a janela está aberta
    notes      text,
    CHECK (ended_at IS NULL OR ended_at > started_at)
);

-- No máximo uma ventilação em andamento por vez.
CREATE UNIQUE INDEX ventilation_events_one_open_idx ON ventilation_events ((true)) WHERE ended_at IS NULL;
CREATE INDEX ventilation_events_started_idx ON ventilation_events (started_at);
