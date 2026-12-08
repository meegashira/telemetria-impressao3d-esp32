#!/usr/bin/env bash
# Passo 4 (e toda atualização depois): envia os arquivos para a VM e sobe
# broker, backend, Grafana e Caddy.
#
#   ./infra/04-enviar-e-subir.sh
#
# Rode de novo sempre que mudar o backend, os dashboards (gerados por
# grafana/tools) ou a configuração do broker: só o que mudou é recriado.
#
# Envia (por SSH, com tar; nada a instalar):
#   docker-compose.azure.yml, mqtt/, backend/, grafana/ (Dockerfile,
#   provisioning, dashboards) e infra/Caddyfile;
#   um .env gerado a partir do .env, trocando o banco pelo do Azure
#   (PG_HOST, POSTGRES_PASSWORD = AZ_PG_SENHA) e acrescentando
#   GRAFANA_DOMINIO. Ele fica só na VM (permissão 600) e não é impresso.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/comum.sh"
precisa AZ_VM_USUARIO AZ_DNS AZ_REGIAO AZ_PG_SERVIDOR AZ_PG_SENHA

passo "Esperando a instalação inicial da VM (cloud-init)"
ssh_vm 'cloud-init status --wait >/dev/null && docker --version && docker compose version'

passo "Enviando os arquivos para ~/telemetria"
(cd "$SRC_DIR" && tar czf - \
    --exclude='__pycache__' --exclude='.pytest_cache' --exclude='*.egg-info' \
    docker-compose.azure.yml mqtt/mosquitto.conf mqtt/entrypoint.sh \
    backend grafana/Dockerfile grafana/provisioning grafana/dashboards \
    infra/Caddyfile) \
  | ssh_vm 'mkdir -p ~/telemetria/logs && tar xzf - -C ~/telemetria'

passo "Gerando o .env da VM"
{
  # Tudo do .env, menos o que muda na nuvem.
  grep -vE '^(POSTGRES_PASSWORD|PG_HOST|GRAFANA_DOMINIO|APP_UID|APP_GID)=' "$SRC_DIR/.env"
  echo "POSTGRES_PASSWORD=$AZ_PG_SENHA"
  echo "PG_HOST=$PG_HOST"
  echo "GRAFANA_DOMINIO=$VM_DOMINIO"
  echo "APP_UID=1000"
  echo "APP_GID=1000"
} | ssh_vm 'umask 077 && cat > ~/telemetria/.env'

passo "Subindo os contêineres (a primeira vez baixa e constrói as imagens: alguns minutos)"
ssh_vm 'cd ~/telemetria && docker compose -f docker-compose.azure.yml up -d --build --remove-orphans \
        && docker compose -f docker-compose.azure.yml ps'

echo
echo "Grafana: https://$VM_DOMINIO  (o certificado sai em até 1 min no primeiro acesso)"
echo "Broker:  mqtt://$VM_DOMINIO:1883"
echo "Logs:    ssh $AZ_VM_USUARIO@$VM_DOMINIO 'cd telemetria && docker compose -f docker-compose.azure.yml logs -f backend'"
echo "Próximo passo (só na migração): ./infra/05-copiar-dados.sh"
