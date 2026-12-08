# Infraestrutura (Azure)

Decisões de 24/11/2026:

| Item | Escolha | Motivo |
|---|---|---|
| Broker, backend e Grafana | **uma VM** `Standard_B2ats_v2` com o mesmo Docker Compose do PC (`docker-compose.azure.yml`) | No Azure Container Apps, uma porta TCP pública (MQTT) só funciona com uma rede virtual própria, com 2 IPs fixos pagos. O broker e o backend (cliente MQTT sempre conectado) também não escalam a zero. |
| Banco | **Azure Database for PostgreSQL Flexible Server**, `Standard_B1ms`, PostgreSQL **16**, 32 GB, TimescaleDB (edição Apache) | gerenciado, com backup; nunca PG 17 (incompatibilidade com TimescaleDB no Azure) |
| Região | **chilecentral** (reserva: northcentralus) | a política da assinatura de estudante permite só spaincentral, northcentralus, southafricanorth, francecentral e chilecentral. A B2ats v2 está bloqueada em francecentral. Chile é a mais próxima do Brasil. |
| Operação | **coleta contínua** (tudo ligado 24 h) | mantém as noites de referência sem evento e não depende do PC acordado. Desligar a VM quase não economiza: o IP fixo é cobrado mesmo desligado. |
| HTTPS do Grafana | **sim**, com Caddy e Let's Encrypt (gratuito, renovação automática) | a senha de administrador e os formulários que gravam no banco não podem trafegar abertos |
| TLS do MQTT | **ainda não** (porta 1883 aberta, com senha e ACL) | pendência. Exige mudar o firmware (`mqtts://` + certificado raiz) e regravar o ESP32. |

## Custos (estimativa mensal, US$)

| Recurso | Dentro do gratuito* | Fora do gratuito |
|---|---|---|
| VM B2ats v2 | 0 (750 h/mês) | ~7 |
| Disco SSD Premium 64 GB (P6) | 0 (cobrança R$ 0,00 em 05/12/2026) | ~10 |
| IP público estático | **~3,65 (sempre cobrado)** | ~3,65 |
| PostgreSQL B1ms + 32 GB + backup | 0 (750 h/mês) | ~16 |
| Tráfego de saída | 0 | 0 |
| **Total** | **~4** | ~37 |

\* Serviços gratuitos por 12 meses, **se a oferta valer para a assinatura**. Confira no portal, em *Assinaturas → Serviços gratuitos*. Crie também um **orçamento com alerta** (*Gerenciamento de Custos → Orçamentos*, por exemplo US$ 10). Ele é gratuito e avisa se algo sair do previsto.

O que gera custo e não desliga sozinho: a VM, o banco e o IP. Para apagar **tudo** de uma vez:

```bash
az group delete --name az-grupo-telemetria   # o AZ_GRUPO do infra/azure.env
```

## Pré-requisitos (no WSL)

- **Azure CLI**, com login na assinatura de estudante. Rode os scripts do WSL, não do Cloud Shell: eles usam o Docker do PC, os arquivos do projeto e a sua chave SSH.
  ```bash
  curl -sL https://aka.ms/InstallAzureCLIDeb | sudo bash
  az login --use-device-code
  az account show --output table
  ```
- **Ambiente local rodando** (`docker compose up -d` na raiz do repositório). Os passos 3 e 5 usam o `psql` do contêiner `db`, e o 5 copia os dados dele.
- **`infra/azure.env`**, a partir de `infra/azure.env.example` (fica fora do git), com:
  - os nomes dos recursos;
  - o nome DNS da VM;
  - a senha do administrador do banco (`openssl rand -hex 16`);
  - o seu IP público (`curl -s https://api.ipify.org`).

## Passo a passo da migração

Todos os comandos rodam na raiz do repositório. Nenhum é executado automaticamente.

| Passo | Comando | O que faz |
|---|---|---|
| 1 | `./infra/01-criar-banco.sh` | cria o grupo de recursos e o PostgreSQL 16 B1ms (32 GB, sem crescimento automático), libera o TimescaleDB (`azure.extensions`, `shared_preload_libraries`) e reinicia o servidor. Só o seu IP entra no firewall. |
| 2 | `./infra/02-criar-vm.sh` | cria a VM (Ubuntu 22.04, disco de 64 GB, IP estático com nome DNS). O Docker e 1 GiB de swap são instalados pelo cloud-init. Abre as portas 22 (só do seu IP), 1883, 80 e 443, e libera a VM no firewall do banco. |
| 3 | `./infra/03-preparar-banco.sh` | aplica `db/migrations` 001 a 008 no Azure, com os mesmos usuários e senhas do `.env`. Recusa rodar se o esquema já existir. |
| 4 | `./infra/04-enviar-e-subir.sh` | envia os arquivos por SSH, gera o `.env` da VM (banco do Azure e domínio do Grafana) e sobe broker, backend, Grafana e Caddy. **Rode de novo a cada mudança** no backend, nos dashboards ou no broker. |
| 5 | `./infra/05-copiar-dados.sh` | **para o backend local**, copia todas as tabelas para o Azure (conferindo as contagens) e ajusta as sequências de id. Recusa rodar se o Azure já tiver dados. |
| 6 | grave o ESP32 | em `firmware-v2/src/secrets.h`: `#define MQTT_BROKER_URI "mqtt://<AZ_DNS>.chilecentral.cloudapp.azure.com:1883"` (usuário e senha do MQTT iguais aos de hoje) |

Entre os passos 5 e 6, as leituras publicadas se perdem, por alguns minutos. Não registre impressões ou ventilações no Grafana do Azure antes do passo 5.

### Teste dos passos 3 e 5 sem o Azure

Os passos 3 e 5 podem ser testados contra um banco descartável na rede do Compose. Nesse modo, o backend local não é parado:

```bash
docker run -d --rm --name azteste --network telemetria -e POSTGRES_USER=<POSTGRES_USER> \
  -e POSTGRES_PASSWORD=<AZ_PG_SENHA> -e POSTGRES_DB=<POSTGRES_DB> timescale/timescaledb:2.17.2-pg16
INFRA_TESTE_HOST=azteste ./infra/03-preparar-banco.sh
INFRA_TESTE_HOST=azteste ./infra/05-copiar-dados.sh
docker rm -f azteste
```

Rodado em 24/11/2026: o esquema ficou igual ao local, e todas as tabelas foram copiadas com as contagens conferidas.

## Depois da migração

- **Grafana:** `https://<AZ_DNS>.chilecentral.cloudapp.azure.com` (mesmo login do PC).
- **Logs:**
  ```bash
  ssh azureuser@<domínio> 'cd telemetria && docker compose -f docker-compose.azure.yml logs -f backend'
  ```
  Para o broker, troque `backend` por `mosquitto`.
- **Banco pelo DBeaver:** host `<AZ_PG_SERVIDOR>.postgres.database.azure.com`, porta 5432, SSL `require`. Só o IP de `AZ_MEU_IP` entra; se o seu IP mudar, atualize a regra do firewall:
  ```bash
  az postgres flexible-server firewall-rule update -g <grupo> --server-name <servidor> \
    --name <regra> --start-ip-address <novo> --end-ip-address <novo>
  ```
  Veja o nome da regra com `firewall-rule list`.
- **SSH:** o acesso é liberado só para o `AZ_MEU_IP`. Se o seu IP mudar, atualize a regra `ssh-meu-ip`:
  ```bash
  az network nsg rule update -g <grupo> --nsg-name <vm>NSG --name ssh-meu-ip \
    --source-address-prefixes <novo-ip>
  ```

## Limitações e próximos passos

- **TLS no MQTT** (porta 8883):
  - broker com certificado do Let's Encrypt (o mesmo nome DNS);
  - no firmware, `mqtts://` e o certificado raiz ISRG Root X1/X2 num arquivo `firmware-v2/src/ca_cert.h` (a criar), aplicado só quando a URI começa com `mqtts://`;
  - uma regravação do ESP32.
- **Ferramentas do PC:** `tools/impressao.sh` e `tools/ventilacao.sh` ainda gravam no banco local. Depois da migração, registre os eventos pelos formulários do Grafana. O `tools/simular.sh` já exporta do Azure por padrão (`--banco azure`; `--banco local` lê o banco do PC). Ele usa o `infra/azure.env`, e o seu IP precisa estar no firewall do banco.
