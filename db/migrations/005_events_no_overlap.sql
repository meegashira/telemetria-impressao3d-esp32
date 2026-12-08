-- Impressões não se sobrepõem (há uma impressora), nem ventilações entre si.
-- A regra fica no banco para valer em qualquer caminho de registro: os
-- scripts (tools/impressao.sh, tools/ventilacao.sh) e os formulários do
-- Grafana. Um evento sem fim (em andamento) vai até o infinito.
-- A restrição usa um índice GiST sobre o intervalo [início, fim); não precisa
-- de extensão (só o operador && de intervalos).

ALTER TABLE print_events
    ADD CONSTRAINT print_events_no_overlap
    EXCLUDE USING gist (tstzrange(started_at, coalesce(ended_at, 'infinity'::timestamptz)) WITH &&);

ALTER TABLE ventilation_events
    ADD CONSTRAINT ventilation_events_no_overlap
    EXCLUDE USING gist (tstzrange(started_at, coalesce(ended_at, 'infinity'::timestamptz)) WITH &&);
