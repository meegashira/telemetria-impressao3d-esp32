from datetime import datetime, timedelta, timezone

from telemetria.alerts import AlertEngine

T0 = datetime(2026, 11, 22, 22, 0, tzinfo=timezone.utc)  # 19:00 em Brasília
DEV = "esp32-E6E65C"


def leitura(pm25=8, hcho=0.010):
    return {"pm1": 5, "pm25": pm25, "pm10": 10, "hcho": hcho}


def alimentar(engine, n, inicio=T0, dev=DEV, **campos):
    """n leituras a cada 10 s; devolve (eventos, horário da próxima)."""
    eventos = []
    for i in range(n):
        eventos += engine.on_reading(inicio + timedelta(seconds=10 * i), dev, "bruto", leitura(**campos))
    return eventos, inicio + timedelta(seconds=10 * n)


def regras(eventos):
    return [(e.rule, e.state) for e in eventos]


def test_ar_normal_nao_gera_evento():
    eventos, _ = alimentar(AlertEngine(), 400)
    assert eventos == []


def test_hcho_media_30min_alerta_e_normaliza():
    eng = AlertEngine()
    _, t = alimentar(eng, 180, hcho=0.010)            # 30 min normais
    eventos, t = alimentar(eng, 180, inicio=t, hcho=0.150)  # 30 min altos
    assert regras(eventos) == [("hcho_30min", "alerta")]
    assert "0,1 mg/m³" in eventos[0].message and "OMS" in eventos[0].message
    # Volta: a média de 30 min precisa cair abaixo de 90 % do limiar.
    eventos, _ = alimentar(eng, 180, inicio=t, hcho=0.010)
    assert regras(eventos) == [("hcho_30min", "normal")]


def test_media_30min_exige_80_por_cento_das_leituras():
    # Só 10 min de dados, todos acima do limiar: ainda não há média válida.
    eventos, _ = alimentar(AlertEngine(), 60, hcho=0.200)
    assert ("hcho_30min", "alerta") not in regras(eventos)


def test_hcho_pico_nr15_e_imediato():
    eng = AlertEngine()
    eventos = eng.on_reading(T0, DEV, "bruto", leitura(hcho=2.5))
    assert regras(eventos) == [("hcho_pico", "alerta")]
    assert "NR-15" in eventos[0].message


def test_pm25_media_5min():
    eng = AlertEngine()
    _, t = alimentar(eng, 30, pm25=8)
    eventos, t = alimentar(eng, 30, inicio=t, pm25=60)
    assert regras(eventos) == [("pm25_5min", "alerta")]
    # 33 µg/m³ fica entre 90 % do limiar (31,5) e o limiar: não normaliza.
    eventos, t = alimentar(eng, 30, inicio=t, pm25=33)
    assert eventos == []
    eventos, _ = alimentar(eng, 30, inicio=t, pm25=20)
    assert regras(eventos) == [("pm25_5min", "normal")]


def test_um_unico_evento_por_transicao():
    eng = AlertEngine()
    eventos = [e for i in range(100) for e in eng.on_reading(T0 + timedelta(seconds=10 * i), DEV, "bruto", leitura(hcho=3.0))]
    assert regras(eventos).count(("hcho_pico", "alerta")) == 1


def test_fluxos_de_borda_sao_ignorados():
    eng = AlertEngine()
    assert eng.on_reading(T0, DEV, "deadband", leitura(hcho=3.0)) == []
    assert eng.on_reading(T0, DEV, "sdt", leitura(hcho=3.0)) == []


def test_no_offline_e_volta():
    eng = AlertEngine()
    _, t = alimentar(eng, 3)
    assert eng.check_offline(t + timedelta(minutes=4)) == []
    eventos = eng.check_offline(t + timedelta(minutes=6))
    assert regras(eventos) == [("no_offline", "alerta")]
    assert eng.check_offline(t + timedelta(minutes=7)) == []          # não repete
    eventos = eng.on_reading(t + timedelta(minutes=8), DEV, "bruto", leitura())
    assert regras(eventos) == [("no_offline", "normal")]


def test_mensagem_em_horario_de_brasilia():
    eventos = AlertEngine().on_reading(T0, DEV, "bruto", leitura(hcho=2.5))
    assert "22/11 19:00" in eventos[0].message
