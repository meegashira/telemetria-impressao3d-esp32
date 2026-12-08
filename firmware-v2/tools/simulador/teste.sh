#!/usr/bin/env bash
# Confere o simulador com dados sintéticos de resultado conhecido.
# Rodar com: make teste
set -euo pipefail
cd "$(dirname "$0")"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
CAB="t_ms,pm1,pm25,pm10,count_03um,temperature,humidity,hcho,iqar,voc_index,nox_index,sraw_voc,sraw_nox,uptime_s,rssi"

falhas=0
confere() {  # confere <descrição> <obtido> <esperado>
  if [[ "$2" == "$3" ]]; then echo "ok    $1 = $2"; else echo "FALHA $1: obtido '$2', esperado '$3'"; falhas=$((falhas+1)); fi
}
campo() {  # campo <arquivo> <modo> <coluna>: valor da coluna na linha do modo
  awk -F, -v m="$2" -v c="$3" 'NR==1{for(i=1;i<=NF;i++) if($i==c) k=i; next} $1==m{print $k; exit}' "$1"
}

# 1) 1 h constante (360 amostras): sem mudanças, só a primeira + heartbeats
#    de 10 min (aos 10, 20, 30, 40 e 50 min) = 6 mensagens; erro zero.
{ echo "$CAB"; for i in $(seq 0 359); do echo "$((1795000000000 + i*10000)),8,10,12,900,25.0,60.0,0.010,27,100,1,30000,15000,$((i*10)),-60"; done; } > "$TMP/constante.csv"
./simulador --congelado 0 --leituras "$TMP/constante.csv" --saida "$TMP" --alfa 1 >/dev/null
confere "constante: mensagens do bruto" "$(campo "$TMP/resumo.csv" bruto mensagens)" 360
confere "constante: mensagens do deadband" "$(campo "$TMP/resumo.csv" deadband mensagens)" 6
confere "constante: mensagens do SDT" "$(campo "$TMP/resumo.csv" sdt mensagens)" 6
confere "constante: erro máx. PM2,5 do deadband" "$(campo "$TMP/resumo.csv" deadband pm25_erro_max)" 0.0000
confere "constante: erro máx. PM2,5 do SDT" "$(campo "$TMP/resumo.csv" sdt pm25_erro_max)" 0.0000

# 2) Degrau de PM2,5 (10 -> 40 aos 30 min) durante uma impressão de 20 a 40 min:
#    os dois modos detectam, o pico enviado é 40 e a série reconstruída é exata.
{ echo "$CAB"; for i in $(seq 0 359); do pm=$([[ $i -lt 180 ]] && echo 10 || echo 40); echo "$((1795000000000 + i*10000)),8,$pm,$((pm+2)),900,25.0,60.0,0.010,27,100,1,30000,15000,$((i*10)),-60"; done; } > "$TMP/degrau.csv"
{ echo "inicio_ms,fim_ms,filamento"; echo "$((1795000000000 + 1200000)),$((1795000000000 + 2400000)),PLA"; } > "$TMP/eventos.csv"
./simulador --congelado 0 --leituras "$TMP/degrau.csv" --impressoes "$TMP/eventos.csv" --saida "$TMP" --alfa 1 --margem 0 >/dev/null
confere "degrau: impressão detectada pelo deadband" "$(campo "$TMP/resumo.csv" deadband impressoes_detectadas)" 1
confere "degrau: impressão detectada pelo SDT" "$(campo "$TMP/resumo.csv" sdt impressoes_detectadas)" 1
confere "degrau: perda de pico do deadband" "$(campo "$TMP/resumo.csv" deadband pm25_maior_perda_de_pico)" 0.00
confere "degrau: perda de pico do SDT" "$(campo "$TMP/resumo.csv" sdt pm25_maior_perda_de_pico)" 0.00
confere "degrau: erro máx. PM2,5 do deadband" "$(campo "$TMP/resumo.csv" deadband pm25_erro_max)" 0.0000
confere "degrau: erro máx. PM2,5 do SDT" "$(campo "$TMP/resumo.csv" sdt pm25_erro_max)" 0.0000
confere "degrau: SDT envia com 10 s de atraso em média (>0)" "$(awk -F, 'NR>1 && $1=="sdt"{print ($NF>0)?"sim":"nao"}' "$TMP/resumo.csv")" sim

# 3) Limiar maior que o degrau e sem heartbeat: o deadband não detecta a
#    impressão e o pico não chega (com heartbeat, o envio dos 30 min levaria o 40).
./simulador --congelado 0 --leituras "$TMP/degrau.csv" --impressoes "$TMP/eventos.csv" --saida "$TMP" --alfa 1 --margem 0 --pm25 50 --heartbeat 0 >/dev/null
confere "degrau com limiar 50: deadband não detecta" "$(campo "$TMP/resumo.csv" deadband impressoes_detectadas)" 0
confere "degrau com limiar 50: perda de pico = 30" "$(campo "$TMP/resumo.csv" deadband pm25_maior_perda_de_pico)" 30.00

# 4) Com heartbeat, a mesma configuração não "detecta" (não houve envio por
#    mudança), mas o heartbeat dos 30 min leva o pico: perda zero.
./simulador --congelado 0 --leituras "$TMP/degrau.csv" --impressoes "$TMP/eventos.csv" --saida "$TMP" --alfa 1 --margem 0 --pm25 50 >/dev/null
confere "degrau com limiar 50 e heartbeat: não detecta" "$(campo "$TMP/resumo.csv" deadband impressoes_detectadas)" 0
confere "degrau com limiar 50 e heartbeat: perda de pico" "$(campo "$TMP/resumo.csv" deadband pm25_maior_perda_de_pico)" 0.00

# 5) Ventilação de 30 a 50 min: cobre 10 min da impressão (20 a 40 min, margem 0);
#    outra, depois do fim, não conta. As métricas não mudam.
{ echo "inicio_ms,fim_ms"; echo "$((1795000000000 + 1800000)),$((1795000000000 + 3000000))"; echo "$((1795000000000 + 3300000)),$((1795000000000 + 3500000))"; } > "$TMP/ventilacoes.csv"
./simulador --congelado 0 --leituras "$TMP/degrau.csv" --impressoes "$TMP/eventos.csv" --ventilacoes "$TMP/ventilacoes.csv" --saida "$TMP" --alfa 1 --margem 0 >/dev/null
confere "ventilação: minutos ventilados na impressão" "$(campo "$TMP/impressoes_resultado.csv" deadband ventilacao_min)" 10.0
confere "ventilação: detecção não muda" "$(campo "$TMP/resumo.csv" deadband impressoes_detectadas)" 1

# 6) PMS congelado (falha do sensor em versões antigas do firmware): 30 min reais
#    variando, 30 min repetindo a mesma leitura e 30 min variando de novo.
#    As 179 repetidas (a 1ª do trecho é real) viram "sem leitura": ficam fora
#    da fidelidade, e o deadband envia na queda e na volta.
{ echo "$CAB"; for i in $(seq 0 539); do
    if [[ $i -ge 180 && $i -lt 360 ]]; then pm=10; n=900; else pm=$((10 + i % 2)); n=$((900 + i % 7)); fi
    echo "$((1795000000000 + i*10000)),8,$pm,12,$n,25.0,60.0,0.010,27,100,1,30000,15000,$((i*10)),-60"; done; } > "$TMP/congelado.csv"
saida=$(./simulador --leituras "$TMP/congelado.csv" --saida "$TMP" --alfa 1 --heartbeat 0)
confere "congelado: leituras descartadas" "$(echo "$saida" | grep -o '[0-9]* congeladas' | cut -d' ' -f1)" 179
confere "congelado: deadband envia a primeira, a queda e a volta" "$(campo "$TMP/resumo.csv" deadband mensagens)" 3
confere "congelado: erro máx. PM2,5 do deadband (fora do trecho)" "$(campo "$TMP/resumo.csv" deadband pm25_erro_max)" 1.0000
./simulador --congelado 0 --leituras "$TMP/congelado.csv" --saida "$TMP" --alfa 1 --heartbeat 0 >/dev/null
confere "congelado com --congelado 0: só a primeira" "$(campo "$TMP/resumo.csv" deadband mensagens)" 1

# 7) PMS null no banco (firmware corrigido): mesmo efeito, sem precisar detectar
#    (detecção desligada porque o sinal sintético é constante).
{ echo "$CAB"; for i in $(seq 0 359); do
    if [[ $i -ge 120 && $i -lt 240 ]]; then pms=",,,,,,,"; else pms="8,10,12,900,25.0,60.0,0.010,27"; fi
    echo "$((1795000000000 + i*10000)),$pms,100,1,30000,15000,$((i*10)),-60"; done; } > "$TMP/nulo.csv"
saida=$(./simulador --congelado 0 --leituras "$TMP/nulo.csv" --saida "$TMP" --alfa 1 --heartbeat 0)
confere "null: leituras sem PMS contadas" "$(echo "$saida" | grep -o '[0-9]* leituras null' | cut -d' ' -f1)" 120
confere "null: deadband envia a primeira, a queda e a volta" "$(campo "$TMP/resumo.csv" deadband mensagens)" 3
confere "null: SDT envia a primeira, a queda e a volta" "$(campo "$TMP/resumo.csv" sdt mensagens)" 3
confere "null: erro máx. PM2,5 do SDT" "$(campo "$TMP/resumo.csv" sdt pm25_erro_max)" 0.0000

# 8) Efeito nos sensores (impressoes_sensores.csv), no degrau do teste 2:
#    base = 20 min antes da impressão com PM2,5 = 10 parado (desvio 0 -> usa a
#    resolução, 1 µg/m³); pico da média de 5 min = 40 -> efeito 30, z 30.
#    Contagem, sraw e HCHO constantes -> z 0. Só "pm25" acima do limiar: fraco.
#    (1 h de dados: nenhuma janela sem evento, o limiar fica no piso z = 3.)
sens() {  # sens <coluna>: valor na impressão 1
  awk -F, -v c="$1" 'NR==1{for(i=1;i<=NF;i++) if($i==c) k=i; next} {print $k; exit}' "$TMP/impressoes_sensores.csv"
}
./simulador --congelado 0 --leituras "$TMP/degrau.csv" --impressoes "$TMP/eventos.csv" --saida "$TMP" --alfa 1 --margem 0 >/dev/null
confere "sensores: base de PM2,5" "$(sens pm25_base)" 10.0000
confere "sensores: efeito em PM2,5" "$(sens pm25_efeito)" 30.0000
confere "sensores: z de PM2,5" "$(sens pm25_z)" 30.00
confere "sensores: limiar no piso (sem janelas sem evento)" "$(sens pm25_limiar)" 3.00
confere "sensores: z do sraw_voc" "$(sens sraw_voc_z)" 0.00
confere "sensores: classificação" "$(sens classificacao)" fraco
confere "sensores: quais" "$(sens sinais)" pm25
confere "resumo: impressões com sinal fraco" "$(campo "$TMP/resumo.csv" deadband impressoes_sinal_fraco)" 1
confere "resumo: detectadas entre as de sinal fraco" "$(campo "$TMP/resumo.csv" deadband detectadas_sinal_fraco)" 1
./simulador --congelado 0 --leituras "$TMP/degrau.csv" --impressoes "$TMP/eventos.csv" --saida "$TMP" --alfa 1 --margem 0 --pm25 50 --heartbeat 0 >/dev/null
confere "limiar 50: com sinal, mas o deadband não detecta" "$(campo "$TMP/resumo.csv" deadband detectadas_sinal_fraco)" 0

# 9) sraw_voc cai para 29700 por 200 s numa base que alterna 29950/30050: a
#    média de 5 min (30 leituras) da base é 30000; no pior momento, 20 leituras
#    de 29700 e 10 da base -> 29800: queda de 200 ticks. Junto, o PM2,5 sobe
#    para 30: dois sinais -> forte.
{ echo "$CAB"; for i in $(seq 0 359); do
    if [[ $i -ge 180 && $i -lt 200 ]]; then sr=29700; pm=30; else sr=$((30000 + (i % 2) * 100 - 50)); pm=10; fi
    echo "$((1795000000000 + i*10000)),8,$pm,12,900,25.0,60.0,0.010,27,100,1,$sr,15000,$((i*10)),-60"; done; } > "$TMP/sraw.csv"
./simulador --congelado 0 --leituras "$TMP/sraw.csv" --impressoes "$TMP/eventos.csv" --saida "$TMP" --margem 0 >/dev/null
# (as primeiras médias de 5 min dos dados são parciais e entram na base: ~199)
confere "sraw: queda da média de 5 min (~200)" "$(awk -v x="$(sens sraw_voc_efeito)" 'BEGIN{print (x > 199 && x < 201)}')" 1
confere "sraw + PM2,5: forte" "$(sens classificacao)" forte
confere "sraw + PM2,5: quais" "$(sens sinais)" "pm25;sraw_voc"

# 10) Impressão logo no início dos dados: sem linha de base.
{ echo "inicio_ms,fim_ms,filamento"; echo "$((1795000000000 + 30000)),$((1795000000000 + 600000)),PLA"; } > "$TMP/cedo.csv"
./simulador --congelado 0 --leituras "$TMP/degrau.csv" --impressoes "$TMP/cedo.csv" --saida "$TMP" >/dev/null
confere "sem base: classificação" "$(sens classificacao)" "sem base"

# 11) Limiar medido nas janelas sem evento: 24 h em que a contagem alterna
#     entre 9,00 e 9,10 /cm³ e, a cada 2 h, sobe para 9,60 por 10 min (sem
#     impressão registrada). Nessas janelas o z da contagem fica alto, então o
#     limiar dela sobe acima do piso 3, e uma impressão de 20 min com uma
#     subida um pouco menor (9,50) NÃO conta como sinal: é menor que a variação
#     normal desse "ambiente".
{ echo "$CAB"; for i in $(seq 0 8639); do
    if (( i % 720 >= 300 && i % 720 < 360 )); then
      if (( i / 720 == 10 )); then n=950; else n=960; fi   # bloco 10: a impressão
    else n=$((900 + (i % 2) * 10)); fi
    echo "$((1795000000000 + i*10000)),8,10,12,$n,25.0,60.0,0.010,27,100,1,30000,15000,$((i*10)),-60"; done; } > "$TMP/dia.csv"
ini=$((1795000000000 + 20 * 3600000 + 2700000)); fim=$((ini + 1200000))
{ echo "inicio_ms,fim_ms,filamento"; echo "$ini,$fim,PLA"; } > "$TMP/imp_dia.csv"
./simulador --congelado 0 --leituras "$TMP/dia.csv" --impressoes "$TMP/imp_dia.csv" --saida "$TMP" --margem 0 >/dev/null
confere "dia: janelas sem evento suficientes" "$(( $(sens janelas_sem_evento) >= 20 ))" 1
confere "dia: limiar da contagem acima do piso" "$(awk -v x="$(sens contagem_limiar)" 'BEGIN{print (x > 3)}')" 1
confere "dia: a subida de sempre não é sinal" "$(sens classificacao)" nao

# 12) Relógio do ESP32: as mesmas leituras (uma onda de HCHO, que faz o SDT
#     guardar pontos conforme a inclinação; desvio E = 0,001) com horário de
#     chegada exato e com atraso de rede de até ±4,5 s dão o MESMO resultado,
#     porque os algoritmos usam o uptime_s (exato, a cada 10 s). Sem o uptime_s
#     (zerado), o simulador cai no horário de chegada e o resultado muda: é o
#     que acontecia antes da correção.
onda() {  # onda <atraso 0|1> <uptime 0|1>
  echo "$CAB"; for i in $(seq 0 719); do
    j=$(( $1 ? (i * 7919) % 9000 - 4500 : 0 ))
    h=$(awk -v i=$i 'BEGIN{printf "%.3f", 0.050 + 0.040 * sin(i / 40.0)}')
    echo "$((1795000000000 + i*10000 + j)),8,10,12,900,25.0,60.0,$h,27,100,1,30000,15000,$(( $2 ? i*10 : 0 )),-60"; done
}
sdt_msgs() { ./simulador --congelado 0 --leituras "$1" --saida "$TMP" --hcho 0.001 >/dev/null; campo "$TMP/resumo.csv" sdt mensagens; }
onda 0 1 > "$TMP/onda_exata.csv"; onda 1 1 > "$TMP/onda_atrasada.csv"; onda 1 0 > "$TMP/onda_sem_uptime.csv"
exata=$(sdt_msgs "$TMP/onda_exata.csv")
confere "relógio: SDT igual com e sem atraso de rede" "$(sdt_msgs "$TMP/onda_atrasada.csv")" "$exata"
confere "relógio: com o horário de chegada o SDT muda" "$(( $(sdt_msgs "$TMP/onda_sem_uptime.csv") != exata ))" 1

echo
[[ $falhas -eq 0 ]] && echo "Todos os testes passaram." || { echo "$falhas teste(s) falharam."; exit 1; }
