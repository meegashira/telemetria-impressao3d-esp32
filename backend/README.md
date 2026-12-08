# Backend (Python)

Serviço de ingestão: assina os tópicos do nó sensor no broker, valida cada
mensagem e grava no PostgreSQL/TimescaleDB. Python 3.12, `paho-mqtt` 2.x e
`psycopg` 3.x.

```
src/telemetria/
  __main__.py   # python -m telemetria: cliente MQTT (paho) e reconexão
  config.py     # variáveis de ambiente
  payload.py    # tópicos e JSON (lógica pura, testada)
  service.py    # regras de ingestão: o que gravar e o que ignorar (testado)
  storage.py    # INSERTs no banco (psycopg), com reconexão
  alerts.py     # regras de alerta (lógica pura, testada)
  notificador.py   # envio automático dos alertas, numa thread separada
  email_alerta.py  # envio por e-mail (SMTP); só biblioteca padrão
  alerta_teste.py  # python -m telemetria.alerta_teste: UMA mensagem de teste
tests/          # pytest, sem broker nem banco reais
```

## Comportamento

- Assina `<prefixo>/+/state` e `<prefixo>/+/status` com QoS 1.
- **Leitura (`state`):** exige `pm1`, `pm25` e `pm10`; os demais campos podem
  ser `null` ou estar ausentes. Tipos errados invalidam a mensagem. Campos
  desconhecidos são aceitos e ficam só na coluna `payload` (JSON completo).
  O horário gravado é o de recebimento, menos o `age_ms` opcional (inteiro de
  0 a 1 h), que o fluxo `-sdt` usa porque envia a amostra anterior.
- **Nó e modo de envio:** o id do tópico (`esp32-E6E65C-sdt`) é separado em
  `node_id` (`esp32-E6E65C`) e `stream` (`bruto`, `deadband` ou `sdt`), as
  colunas do banco (`db/migrations/008_sensor_node.sql`). Na primeira mensagem
  de um nó, o backend o cadastra em `sensor_node` (as leituras têm chave
  estrangeira para essa tabela).
- **Status (`status`):** grava `online`/`offline`. Um status **retido**,
  entregue quando o backend (re)conecta, não é gravado: é o último estado
  conhecido, não um evento novo.
- Mensagens inválidas ou vazias são registradas no log e descartadas. Uma falha
  no banco é registrada e não derruba o serviço; a mensagem se perde.

Não implementado: o IQAr oficial de 24 h (o `iqar` do payload é calculado sobre a leitura instantânea e é só indicativo).

## Alertas

Avaliados a cada leitura do **fluxo bruto** de cada nó (`stream = 'bruto'`;
os modos `deadband` e `sdt` são ignorados), em `alerts.py`. **Limiares provisórios**, definidos em `RULES`:

| Regra | Dispara quando | Referência |
|---|---|---|
| `hcho_30min` | média de 30 min do HCHO > 0,1 mg/m³ | diretriz da OMS (média de 30 min) |
| `hcho_pico` | leitura de HCHO > 2,3 mg/m³ | valor teto da NR-15 |
| `pm25_5min` | média de 5 min do PM2,5 > 35 µg/m³ | padrão de 24 h da EPA, usado como referência de curto prazo |
| `no_offline` | nenhuma leitura por 5 min (verificado a cada 60 s) | operacional |

- Um evento só na **transição**: ao passar do limiar ("alerta") e ao voltar
  abaixo de **90 %** dele ("normal"), para não oscilar em torno do limiar.
- As médias só valem com pelo menos **80 %** das leituras esperadas na janela
  (uma a cada 10 s); logo depois de o backend reiniciar, as médias de 30 min
  levam ~24 min para valer.
- O estado fica em memória: reiniciar o backend zera os alertas ativos.
- **Envio:** ligado por `ALERTAS_ENVIAR=sim` no `.env`. Cada evento, de
  início e de fim de alerta, entra numa fila e é enviado por uma thread
  separada (`notificador.py`), para que a espera do servidor de e-mail não
  trave a recepção MQTT. Depois do envio, ele é gravado na tabela `alerts` com
  `sent = true` (enviado) ou `false` (falhou; o motivo vai para o log). Com
  `ALERTAS_ENVIAR=nao`, ou sem as credenciais do canal, o evento só vai para o
  log ("[não enviado: envio desligado]") e para a tabela (`sent = false`). Em
  todos os casos ele aparece no Grafana como faixa vermelha (anotação
  "Alertas"). O backend informa no início do log se o envio está ligado.

### Canal de envio: e-mail (e teste à mão)

Canal: **e-mail (SMTP)**, em `email_alerta.py` (só biblioteca padrão). Para
conferir a configuração, envie uma mensagem de **teste**:

1. Numa conta Gmail com verificação em duas etapas ativada, crie uma **senha de
   app** (Conta Google > Segurança > Senhas de app). Não use a senha da conta.
2. No `.env`, preencha `SMTP_USER` (o endereço da conta), `SMTP_PASSWORD`
   (a senha de app) e `ALERTA_EMAIL_PARA` (destinatários, separados por
   vírgula). `SMTP_HOST=smtp.gmail.com` e `SMTP_PORT=587` (STARTTLS) já vêm
   preenchidos; a porta 465 usa SSL. Recrie o backend: `docker compose up -d backend`.
3. Envie o e-mail de teste:

   ```bash
   docker compose exec backend python -m telemetria.alerta_teste
   ```

   Mostra "Enviada" ou "FALHOU" com o motivo (a senha nunca aparece) e
   registra o envio na tabela `alerts` (regra `teste`).

## Log

Vai para a saída padrão (`docker logs -f backend`) e, quando `LOG_FILE` está
definido, também para um arquivo com rotação (10 MB, até 5 arquivos antigos).
No `docker-compose.yml`, o arquivo é `logs/backend.log` (pasta montada em
`/logs`, ignorada pelo git), e por isso sobrevive à recriação do contêiner. Os
horários estão em UTC, no formato ISO 8601 com sufixo `Z`, como no banco.

O contêiner roda com o usuário do PC (`APP_UID`/`APP_GID` no `.env`, padrão
1000), para poder escrever em `logs/`.

## Testes

Sem instalar nada no PC, dentro de um contêiner:

```bash
docker run --rm -v "$PWD":/src:ro python:3.12.7-slim sh -c \
  'cp -r /src /tmp/app && cd /tmp/app && pip install -q ".[dev]" && pytest -q'
```

Ou num ambiente virtual local: `python3 -m venv .venv && .venv/bin/pip install -e ".[dev]" && .venv/bin/pytest`.
