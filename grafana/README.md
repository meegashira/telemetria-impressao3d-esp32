# Grafana (provisioning)

Grafana OSS `11.3.0` com o plugin **Business Forms 6.3.1** embutido numa imagem
própria (`Dockerfile`, imagem `grafana:0.1.0`), configurado só por arquivos
(nenhum frontend customizado). Sobe com o restante do ambiente local
(`docker compose up -d --build` na raiz do repositório).

- **Endereço:** <http://localhost:3000> (porta aberta só para o próprio PC).
- **Login:** `GRAFANA_ADMIN_USER` / `GRAFANA_ADMIN_PASSWORD` do `../.env`.

```
provisioning/
  datasources/timescaledb.yaml   # banco, com o usuário somente leitura grafana_reader
  datasources/eventos.yaml       # "Eventos (escrita)": usuário eventos_writer, só para os formulários
  dashboards/telemetria.yaml     # carrega os JSON de dashboards/
dashboards/
  telemetria.json                # dashboard "Telemetria (nó sensor)" (página inicial)
  guia.json                      # "Guia de leitura": valores esperados de cada painel e referências (link no topo)
  registro.json                  # "Registrar eventos": formulários de impressão e ventilação (link no topo)
tools/
  gerar_telemetria.py            # gera dashboards/telemetria.json
  gerar_guia.py                  # gera dashboards/guia.json
  gerar_registro.py              # gera dashboards/registro.json
Dockerfile                       # grafana-oss 11.3.0 + plugin Business Forms 6.3.1
```

## Dashboard "Registrar eventos"

Formulários para registrar as impressões e as ventilações sem terminal (útil
pelo celular, perto da impressora), com as mesmas regras de
`tools/impressao.sh` e `tools/ventilacao.sh`: **Iniciar impressão** (filamento,
duração do fatiador em horas e minutos, "começou há" e observação),
**Encerrar impressão** e **Abrir / fechar janela** (um botão só: fecha a
ventilação em andamento ou abre uma nova, sem duração; o painel "Janela agora"
mostra o estado), mais as listas dos últimos eventos. Erros do banco aparecem em português (ex.: sobreposição
com outra impressão).

- **Plugin:** Business Forms (`volkovlabs-form-panel`), mantido pela Grafana
  Labs em regime de melhor esforço. A 6.3.1 é a última versão que aceita o
  Grafana 11 (as seguintes exigem >= 12.3.0): ao atualizar o Grafana, atualize
  e teste o plugin junto. O plugin fica em `/var/lib/grafana-plugins` dentro
  da imagem (não no volume `grafana-data`, que o esconderia) e não é baixado a
  cada partida do contêiner.
- **Escrita no banco:** os formulários gravam pela fonte de dados
  "Eventos (escrita)", com o usuário `eventos_writer`, que só pode ler e gravar
  `print_events` e `ventilation_events` (`db/migrations/006`). Os gráficos
  continuam no usuário somente leitura. A regra de não sobreposição está no
  banco (`db/migrations/005`), então vale nos formulários e nos scripts.
- **Botão sempre habilitado:** os formulários usam `updateEnabled: "manual"` e
  o código inicial chama `context.panel.enableSubmit()`. No modo padrão
  ("auto") o plugin só habilita o envio depois de algum campo mudar, o que
  impedia, por exemplo, abrir a janela sem observação.
- **SQL montado com texto:** o plugin troca `${payload.campo}` pelo valor no
  SQL (não há consulta parametrizada pela fonte de dados). O código do
  formulário dobra as aspas simples dos textos e converte os números para
  inteiros >= 0; o usuário restrito limita o estrago de qualquer falha.

## Dashboard "Telemetria (nó sensor)"

Seletores no topo: **Nó** (tabela `sensor_node`; o que enviou por último vem
primeiro) e **Modo de envio** (`bruto`, `deadband` ou `sdt`, a coluna `stream`
de `readings`). Os painéis de saúde (conexão, última leitura, recebimento e
disponibilidade), os alertas, os reinícios, as tabelas de eventos e o
diagnóstico sempre usam o fluxo bruto do nó, porque os modos de borda ficam
minutos sem enviar de propósito.
Atualiza a cada 10 s; período padrão: últimas 6 h.

| Linha | Painéis |
|---|---|
| Agora | conexão (online/offline), tempo desde a última leitura, IQAr indicativo e classe, PM2,5 e HCHO atuais |
| Partículas | PM1,0/PM2,5/PM10; IQAr com os limites das classes; número de partículas > 0,3 µm (contagem, em partículas/cm³) |
| Gases | formaldeído (legenda com a série e a diretriz da OMS de 0,1 mg/m³ em 30 min, tracejada; valor teto da NR-15 de 2,3 mg/m³ no título e como linha tracejada; eixo até pelo menos 0,12 mg/m³); índice de VOC (com linha em 100 = média do ambiente); índice de NOx |
| Ambiente | temperatura; umidade com eixo fixo de 0 a 100 % (gráficos separados, sem dois eixos) |
| Conexão | recebimento no período (% de leituras recebidas sobre as esperadas, uma a cada 10 s); mensagens no período do dispositivo selecionado e % em relação ao bruto (a redução de volume da Hipótese 1); faixa de disponibilidade (OK / Parcial / Sem dados por intervalo de no mínimo 2 min; o intervalo em andamento fica em branco); RSSI do Wi-Fi |
| Eventos | tabelas das impressões (com picos de PM2,5, HCHO e VOC e minutos com janela aberta), do **efeito de cada impressão nos sensores** (Δ e z da contagem, PM2,5, `sraw_voc` e HCHO, com média de 5 min, em relação aos 30 min anteriores; resultado forte/fraco/não com limiares fixos de uma impressão de 2 h, copiados do simulador; provisório) e das ventilações do período |
| Diagnóstico do sensor (recolhida) | sinais brutos do SGP41 (`sraw_voc`, que cai com mais VOC, e `sraw_nox`) e tempo ligado do nó (valor atual; se for curto, o nó reiniciou há pouco e o índice de VOC ainda reaprende); sempre do fluxo bruto. Para desenvolvimento: clique no título para abrir |

O firmware publica a cada 10 s exatos (versões anteriores ao ajuste de
cadência publicavam a cada ~10,02 s e, em períodos longos, ficam um pouco abaixo
de 100 %). O recebimento fica verde a partir de 98 %, e a faixa considera OK um
intervalo com pelo menos 90 % das leituras, para absorver pequenos atrasos.

**Impressões:** as impressões registradas com `tools/impressao.sh` aparecem como
faixas (anotação "Impressões") sobre todos os gráficos, com o filamento e a
observação no tooltip. Dá para ocultá-las no botão "Impressões" do topo.
A linha **Eventos**, no fim do dashboard, lista as impressões (início, fim,
duração, filamento, observação, picos de PM2,5 e HCHO, VOC máximo no fluxo
bruto do nó e minutos com janela aberta) e as ventilações do período escolhido.
Os **alertas** do backend aparecem como faixas vermelhas (anotação "Alertas"),
da entrada em alerta até a volta ao normal, com o texto enviado por e-mail
(marcado "[não enviado]" quando o envio está desligado ou falhou).
Os **reinícios do ESP32** aparecem como linhas verticais tracejadas roxas
(anotação "Reinícios do ESP32"), detectados quando o `uptime_s` do fluxo bruto
cai em relação à leitura anterior; a linha fica no horário do boot. Depois de
um reinício o índice de VOC reaprende a referência por horas.
As ventilações registradas com `tools/ventilacao.sh` aparecem do mesmo jeito,
em azul (anotação "Ventilação"), e podem se sobrepor às impressões.

**Temperatura:** o Grafana não tem passo fixo no eixo Y, e o PMS mede com
resolução de 0,1 °C, então o eixo dava zoom em variações mínimas. Duas séries
invisíveis na consulta (`escala_min`/`escala_max`, fora da legenda e do tooltip)
obrigam o eixo a cobrir pelo menos 3 °C em volta dos dados, com extremos em
múltiplos de 0,5 °C; nessa faixa as marcas tendem a ficar de 0,5 em 0,5 °C.

Os gráficos mostram a média por intervalo (`$__timeGroupAlias` com
`time_bucket`), com intervalo mínimo de 10 s. Intervalos sem dado por mais de
15 min aparecem como falha na linha. O limite cobre o heartbeat de 10 min dos
modos de borda (que ficam minutos sem enviar com o ar estável) mais o
arredondamento do intervalo do gráfico: com 2 min por ponto, dois heartbeats
separados por 10 min 10 s ficam a 12 min no gráfico (com 11 min, a linha de
deadband/SDT quebrava). Em períodos acima de ~2 dias o intervalo passa de 5 min
e pode haver falhas. Quedas menores que 15 min aparecem na faixa de
disponibilidade, e a falta de leitura do PMS (null) por menos de 15 min também
fica ligada na linha.

As cores das séries seguem uma paleta categórica em ordem fixa (azul, laranja,
verde-água), validada para daltonismo no tema escuro padrão do Grafana. As cores
do IQAr seguem as classes (verde, amarelo, laranja, vermelho, roxo) e sempre
aparecem com o nome da classe ao lado.

## Como alterar o dashboard

O dashboard provisionado não pode ser salvo pela interface (`allowUiUpdates:
false`), para que o que está versionado seja a única fonte. Os JSON de
`dashboards/` são gerados por scripts Python (só biblioteca padrão), que são
onde as mudanças devem ser feitas:

```bash
python3 grafana/tools/gerar_telemetria.py   # -> dashboards/telemetria.json
python3 grafana/tools/gerar_guia.py         # -> dashboards/guia.json
```

O Grafana relê a pasta `dashboards/` sozinho em alguns segundos (basta
recarregar a página). Não edite os JSON à mão: a próxima geração sobrescreve.
