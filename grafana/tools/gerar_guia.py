#!/usr/bin/env python3
# Gera dashboards/guia.json ("Guia de leitura": valores esperados de cada painel).
#
# O JSON é a fonte que o Grafana carrega (provisionado, sem salvar pela
# interface); este script é o jeito de editá-lo. Altere aqui e rode:
#   python3 grafana/tools/gerar_guia.py
# O Grafana relê a pasta dashboards/ sozinho em alguns segundos.
# Saída padrão: ../dashboards/guia.json (ou o caminho passado como argumento).
import json, os, sys
# Guia de leitura do dashboard: só painéis de texto (Markdown), sem consultas.
panels = []
y = [0]
def secao(titulo, md, h):
    panels.append({"type": "text", "title": titulo, "id": len(panels) + 1,
                   "gridPos": {"h": h, "w": 24, "x": 0, "y": y[0]},
                   "options": {"mode": "markdown", "content": md.strip(),
                               "code": {"language": "plaintext", "showLineNumbers": False, "showMiniMap": False}}})
    y[0] += h

secao("Como usar este guia", """
Valores esperados de cada painel do dashboard **Telemetria (nó sensor)** e o que fazer quando saem da faixa.
As leituras são **instantâneas** (uma a cada 10 s); os limites oficiais citados abaixo se referem a
**médias** (24 h, 30 min etc.), então servem de referência e alerta, não de laudo. Os mesmos textos
aparecem resumidos no ícone **(i)** de cada painel.
""", 4)

secao("Partículas (PMS5003ST)", """
| Grandeza | Esperado (ambiente interno, sem impressão) | Atenção | Referência |
|---|---|---|---|
| **PM2,5** | 0 a 15 µg/m³ | acima de 15 µg/m³ por períodos longos; picos durante a impressão são esperados. Alerta: média de 5 min acima de **35 µg/m³** | IQAr (CONAMA 506/2024): até 15 µg/m³ = Boa (média de 24 h); OMS (2021): 15 µg/m³ (24 h); alerta: padrão de 24 h da EPA (35 µg/m³), usado como referência de curto prazo |
| **PM10** | 0 a 45 µg/m³ | acima de 45 µg/m³ | IQAr: até 45 µg/m³ = Boa (24 h); OMS (2021): 45 µg/m³ (24 h) |
| **PM1,0** | menor ou igual ao PM2,5 | — | sem limite oficial; indica partículas mais finas |
| **Número de partículas > 0,3 µm** | de alguns a algumas dezenas por cm³ | sobe primeiro quando a impressão começa | contagem (número, não massa), sem limite oficial |

**Sem leitura / falhas nas linhas:** se o PMS5003ST fica 30 s sem mandar um quadro válido (falha de
comunicação, sensor sem alimentação), o nó publica os campos dele (PM, contagem, HCHO, temperatura, umidade e IQAr) como
vazios, em vez de repetir a última leitura. Os cards mostram "Sem leitura" e as linhas ficam sem dado; o VOC
e a conexão continuam normais. Confira a fiação do PMS.

A ordem esperada é **PM1,0 ≤ PM2,5 ≤ PM10**. O sensor mede a partir de 0,3 µm: **não conta partículas
ultrafinas** (< 0,1 µm), que são boa parte da emissão de uma impressora FDM. O PM serve como *proxy*.
""", 12)

secao("IQAr (indicativo)", """
| Índice | Classe | MP2,5 (µg/m³, 24 h) | MP10 (µg/m³, 24 h) |
|---|---|---|---|
| 0 – 40 | N1 – Boa | 0 – 15 | 0 – 45 |
| 41 – 80 | N2 – Moderada | 16 – 50 | 46 – 100 |
| 81 – 120 | N3 – Ruim | 51 – 75 | 101 – 150 |
| 121 – 200 | N4 – Muito Ruim | 76 – 125 | 151 – 250 |
| 201 – 400 | N5 – Péssima | 126 – 300 | 251 – 600 |

Resolução CONAMA nº 506/2024, faixas da orientação técnica do MMA (jan/2025). O índice é o **maior** entre
MP2,5 e MP10. O firmware calcula sobre a leitura **instantânea**, então o valor é **só indicativo**: o
oficial usa médias de 24 h. Esperado no dia a dia: **N1 – Boa**.
""", 9)

secao("Gases", """
| Grandeza | Esperado | Atenção | Referência |
|---|---|---|---|
| **Formaldeído (HCHO)** | 0 a 0,02 mg/m³ (a resolução é 0,01) | acima de **0,1 mg/m³** (linha laranja) | OMS (2010): 0,1 mg/m³, média de 30 min |
| | | **2,3 mg/m³** (linha vermelha): valor teto | NR-15, Anexo 11: não pode ser excedido em nenhum momento da jornada |
| **Índice de VOC** | perto de **100** | bem acima de 100 por muito tempo (ex.: > 200) | Sensirion: 100 = média das últimas horas; 1 a 500 |
| **Índice de NOx** | perto de **1** | acima de ~20 | Sensirion: 1 = ar limpo; 1 a 500; sobe com combustão |

- **HCHO:** a faixa de medição confiável do PMS5003ST vai só até ~1 mg/m³; a comparação com 2,3 mg/m³ é
  teórica. A sonda eletroquímica também reage a outros gases (álcool, por exemplo).
- **VOC e NOx são índices relativos, não concentrações.** O VOC compara com a média recente do próprio
  ambiente: um ambiente sempre poluído também tende a 100. Não identifica compostos (ex.: estireno do ABS).
- Depois de cada **reinício do ESP32**, os índices reaprendem a referência: as primeiras horas (VOC) e
  ainda mais tempo (NOx) não são confiáveis. O `null` no início é normal.
- Para conferir se um pico de VOC é gás de verdade ou efeito do algoritmo, abra a linha recolhida
  **Diagnóstico do sensor**, no fim do dashboard: o `sraw_voc` (sinal bruto, que **cai** com mais VOC) não se
  adapta ao ambiente, e o "Tempo ligado" mostra há quanto tempo o ESP32 está ligado.
""", 13)

secao("Ambiente", """
| Grandeza | Esperado | Referência |
|---|---|---|
| **Temperatura** | 20 a 26 °C | ANVISA RE nº 9/2003 (ar interior climatizado): 23 a 26 °C no verão, 20 a 22 °C no inverno |
| **Umidade relativa** | 40 a 65 % | ANVISA RE nº 9/2003: 40 a 65 % no verão, 35 a 65 % no inverno |

Medidas pelo sensor interno do PMS5003ST e usadas para compensar o SGP41. Servem de contexto: a impressora
aquece o ambiente próximo, e a ventilação costuma baixar a temperatura e mudar a umidade. O eixo da
temperatura mostra pelo menos 3 °C, para variações de 0,1 °C (resolução do sensor) não parecerem saltos.
""", 7)

secao("Conexão", """
| Painel | Esperado | Atenção |
|---|---|---|
| **Conexão** | Online | Offline: o broker perdeu o nó (LWT) — energia, Wi-Fi ou reinício |
| **Última leitura há** | menos de 30 s (verde) | 30 a 120 s (laranja): leituras faltando; acima de 120 s (vermelho): nó parado |
| **Recebimento** | 98 % ou mais (verde) | 90 a 98 % (laranja); abaixo de 90 % (vermelho) |
| **Disponibilidade** | faixa toda "OK" | trechos "Parcial" (< 90 % das leituras) ou "Sem dados" |
| **Mensagens no período** | bruto = 100 %; deadband e SDT bem abaixo | sem meta ainda: os parâmetros estão em calibração |
| **Sinal Wi-Fi (RSSI)** | -50 a -67 dBm (bom) | -67 a -80 dBm (razoável); abaixo de -80 dBm: quedas prováveis |

RSSI: mais perto de zero é melhor; cada 10 dB a menos é um décimo da potência. Se o Recebimento cair com
RSSI bom, a causa não é o rádio: veja o broker e o serviço de ingestão na máquina virtual, ou um reinício do ESP32
(`uptime_s` volta a zero). Recebimento, Disponibilidade e Última leitura usam sempre o **fluxo bruto** do nó,
mesmo com os modos de borda selecionados.
""", 10)

secao("Nós, modos de envio e eventos", """
**Seletores no topo:** **Nó** (`esp32-XXXXXX`, o ESP32) e **Modo de envio**. O mesmo nó publica três fluxos
sobre as mesmas amostras de 10 s:

| Modo de envio | O que envia | Esperado |
|---|---|---|
| `bruto` | todas as amostras (envio periódico bruto) | uma mensagem a cada 10 s |
| `deadband` | só quando o valor filtrado se afasta do último enviado (ou heartbeat de 10 min) | poucas mensagens em ar estável; mais durante a impressão |
| `sdt` | só quando a tendência muda (Swinging Door), com a amostra anterior | idem; uma amostra (10 s) atrasado |

Nos modos de borda, a linha fica com degraus ou retas longas: **é o esperado**, porque o receptor só sabe o
que foi enviado. Os limiares são **provisórios**.

**Faixas no tempo** (botões no topo do dashboard): **amarelo = impressão**, **azul = ventilação** (janela
aberta), **vermelho = alerta do backend** (HCHO, PM2,5, PMS sem leitura, nó offline; enviado por e-mail
quando o envio está ligado) e **linha tracejada roxa = reinício do ESP32** (gravação de firmware, falta de energia; depois dele o
índice de VOC reaprende por horas). Registre pelo dashboard **Registrar eventos** (link no topo) ou pelos scripts `tools/impressao.sh` e
`tools/ventilacao.sh`. Picos de PM e VOC dentro das faixas amarelas são o
que o sistema deve detectar; quedas rápidas dentro das azuis são diluição, não fim da emissão. A linha
**Eventos**, no fim do dashboard, lista as impressões (com os picos de PM2,5, HCHO e VOC de cada uma e os
minutos com janela aberta) e as ventilações do período escolhido. A tabela **"Impressões: efeito nos
sensores"** diz se a impressão apareceu nos dados mesmo com o índice de VOC instável: Δ é o pico (média de 5
min) menos a média dos 30 min anteriores, z é Δ dividido pela oscilação normal, e cada sinal tem um limiar
medido em períodos sem impressão. **Forte** = 2 ou mais sinais acima do limiar; **fraco** = 1. Valores
provisórios; a análise completa é feita depois, sobre o fluxo bruto (pasta `analise/`).
""", 16)

dash = {"uid": "guia-telemetria", "title": "Guia de leitura - parâmetros esperados", "tags": ["telemetria"],
        "timezone": "browser", "schemaVersion": 39, "version": 1, "editable": False,
        "time": {"from": "now-6h", "to": "now"}, "timepicker": {"hidden": True},
        "description": "Valores esperados de cada painel do dashboard de telemetria e as referências usadas.",
        "links": [{"title": "Telemetria (nó sensor)", "type": "link", "url": "/d/telemetria",
                   "icon": "dashboard", "targetBlank": False, "keepTime": False, "includeVars": False,
                   "asDropdown": False, "tags": [], "tooltip": "Voltar ao dashboard"}],
        "annotations": {"list": []}, "templating": {"list": []}, "panels": panels}
SAIDA = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "dashboards", "guia.json")
with open(SAIDA, "w", encoding="utf-8") as arq:
    json.dump(dash, arq, ensure_ascii=False, indent=2)
    arq.write("\n")
print(len(panels), "seções")
