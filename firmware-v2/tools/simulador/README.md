# Simulador do processamento de borda

Passa as leituras **brutas** gravadas no banco (`stream = 'bruto'`) (uma a cada 10 s) pelo deadband
e pelo SDT, com o **mesmo código do firmware** (`../../src/core/edge_modes`,
`deadband`, `swinging_door` e `payload`), para escolher os parâmetros com dados
reais. Como todos os modos veem exatamente as mesmas leituras, a comparação é
justa e pode ser refeita com outros parâmetros quantas vezes for preciso.

## Uso

Pelo script, que exporta os dados do banco, compila e roda:

```bash
# na raiz do repositório
tools/simular.sh                                     # parâmetros provisórios de config.h
tools/simular.sh --pm25 2,3,4,5,6 --alfa 1,0.5       # todas as combinações
tools/simular.sh --de "2026-11-23 00:00" --ate "2026-11-28 00:00" --pm25 3,4,5
tools/simular.sh --help
tools/simular.sh --banco local                       # banco do PC (padrão: Azure, com infra/azure.env)
```

Os resultados ficam em `analise/<data-hora>/` (ignorada pelo git):
`resumo.csv`, `impressoes_resultado.csv`, `impressoes_sensores.csv` e os dados exportados
(`leituras.csv`, `impressoes.csv`, `ventilacoes.csv`).

## Métricas

| Métrica | Como é calculada |
|---|---|
| Mensagens | quantidade enviada pelo modo e % do bruto |
| Bytes | payload JSON montado pelo mesmo `buildPayload` do firmware, e pacote MQTT (payload + tópico + cabeçalho do PUBLISH QoS 0), em % do bruto |
| Fidelidade | erro entre o que o receptor enxerga e a leitura bruta, em cada amostra: erro médio e máximo, para PM2,5, HCHO e VOC. Deadband: o último valor recebido vale até o próximo. SDT: interpolação linear entre os pontos recebidos |
| Impressões detectadas | impressões (de `print_events`, do início ao fim + margem) com pelo menos um envio **por mudança** (heartbeat não conta) |
| Perda de pico | pico bruto de PM2,5 na impressão menos o maior valor que o receptor viu nela (o último valor recebido continua valendo) |
| Ventilação | em `impressoes_resultado.csv`, `ventilacao_min`: minutos da janela avaliada de cada impressão em que houve ventilação (de `ventilation_events`). Não entra nas métricas: serve para interpretar a detecção e a perda de pico (a diluição derruba as concentrações) |
| Atraso médio | idade média da amostra enviada (só o SDT envia a amostra anterior) |

## Efeito nos sensores (a impressão aparece nos dados?)

Independe do deadband e do SDT: diz se cada impressão aparece nos sinais que
**não se adaptam ao ambiente** (contagem > 0,3 µm, PM2,5, `sraw_voc` e HCHO).
O índice de VOC fica de fora porque se adapta e fica instável depois de um
reinício.

1. **Suavização:** cada sinal vira a média móvel dos últimos 5 min (`--suave`).
2. **Base e efeito:** média e desvio-padrão da série suavizada nos 30 min antes
   do início (`--base`); efeito = pico da série suavizada na impressão (até o
   fim + margem) menos a média da base (no `sraw_voc`, a **queda**, porque ele
   cai com mais VOC); **z** = efeito / desvio da base (mínimo = resolução do
   sinal: 0,01/cm³, 1 µg/m³, 1 tick, 0,001 mg/m³).
3. **Limiar medido nos dados:** para cada impressão, o simulador calcula o z em
   **janelas sem evento de mesma duração** (deslizando de 15 em 15 min; sem
   impressão, ventilação, nem reinício nas 3 h anteriores) e usa como limiar
   de cada sinal o **percentil 95** (`--percentil`), nunca abaixo de 3
   (`--z`). Assim, por sinal, só ~5 % das janelas sem evento passam do limiar.
   Com menos de 20 janelas sem evento a saída avisa "POUCOS DADOS".
4. **Classificação:** **forte** = 2 ou mais sinais acima do limiar; **fraco**
   = 1; **não** = 0. A saída informa a taxa de alarme falso de cada classe
   nessas janelas sem evento.

Por que assim: com o z ≥ 3 sobre a leitura instantânea, testado em 20 h sem
impressão, 58 a 92 % das janelas pareciam "impressão" (o pico de centenas de
leituras e a deriva lenta do `sraw_voc` passam de 3 desvios com facilidade).
Com a média de 5 min e o limiar pelo percentil 95, o alarme falso do "forte"
caiu para 0 a 5 %.

Resultado em `impressoes_sensores.csv` (uma linha por impressão: base,
desvio, pico, efeito, z e limiar de cada sinal; número de janelas sem evento;
alarme falso; classificação e sinais). No `resumo.csv`,
`impressoes_sinal_forte`/`detectadas_sinal_forte` e
`impressoes_sinal_fraco`/`detectadas_sinal_fraco`: das impressões que os
sensores mostram, quantas cada modo detectou (um limiar de deadband/SDT que
perde impressões com sinal forte está alto demais). **Provisório:** 5 min,
30 min, percentil 95, piso 3 e a regra forte/fraco (tratamento estatístico
descritivo).

O Grafana mostra o mesmo cálculo na tabela "Impressões: efeito nos sensores",
mas com limiares **fixos** (os de uma impressão de 2 h, copiados de uma
análise do simulador para `grafana/tools/gerar_telemetria.py`). Para
impressões bem mais curtas ou longas, vale o resultado do simulador.

## Relógio

Os algoritmos usam o **relógio do ESP32** (`uptime_s`, a cada 10 s exatos),
não o horário gravado, que é o de chegada ao backend e varia alguns segundos
com a rede. O SDT calcula inclinações com o tempo entre amostras, e com o
horário de chegada divergia do firmware (22/11/2026: 262 mensagens simuladas
contra 256 reais; com o `uptime_s`, 255; o deadband bateu exato, 381 x 381,
nos dois casos). Num reinício (o `uptime_s` cai), o relógio continua pelo
horário de chegada. As janelas das impressões e ventilações continuam no
horário real.

## PMS sem leitura

Leituras com os campos do PMS `null` (firmware corrigido) e **trechos
congelados** (versões antigas do firmware repetiam a última leitura quando o
sensor falhava, como se fosse nova) são tratados como "PMS sem leitura": ficam
fora da fidelidade e dos picos, e o deadband e o SDT veem a queda e a volta do
PMS, como no firmware atual. Um trecho congelado é uma sequência de 12 ou mais
leituras (2 min) com os 7 campos do PMS idênticos; a primeira é real e fica.
Leituras reais sempre variam em algum campo (a contagem de partículas muda a
cada segundo). `--congelado N` muda o tamanho mínimo (0 desliga). O total
descartado aparece no início da saída.

Uma mensagem com o sensor `null` avisa o receptor de que não há valor: na
reconstrução, nada é mantido depois dela e o SDT não interpola através dela.

## Arquivos

- `simulador.cpp` — leitura dos CSV, simulação e métricas.
- `Makefile` — `make` compila; `make teste` roda `teste.sh`.
- `teste.sh` — confere o simulador com dados sintéticos de resultado conhecido
  (sinal constante, degrau numa impressão, limiar grande demais, heartbeat
  levando o pico, minutos de ventilação numa impressão, trecho congelado e PMS `null`, relógio do ESP32 com atraso de rede, efeito nos sensores: média de 5 min, z, queda do `sraw_voc`, forte/fraco, sem base, limiar medido em 24 h sintéticas).
