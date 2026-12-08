-- Registro das impressões, para separar nos dados o que é ruído de fundo do
-- que é emissão de impressão (análise dos limiares do processamento de borda).
-- Preenchido pelo script tools/impressao.sh; aparece como faixas no Grafana.

CREATE TABLE print_events (
    id         serial      PRIMARY KEY,
    started_at timestamptz NOT NULL,
    ended_at   timestamptz,            -- NULL enquanto a impressão está em andamento
    filament   text        NOT NULL,   -- ex.: PLA, PETG, ABS
    notes      text,
    CHECK (ended_at IS NULL OR ended_at > started_at)
);

-- No máximo uma impressão em andamento por vez (há uma impressora).
CREATE UNIQUE INDEX print_events_one_open_idx ON print_events ((true)) WHERE ended_at IS NULL;
CREATE INDEX print_events_started_idx ON print_events (started_at);
