#!/usr/bin/env bash
# Passo 2: VM com Docker (broker MQTT, backend e Grafana) e regras de rede.
#
#   ./infra/02-criar-vm.sh
#
# CUSTO:
#   - VM B2ats v2 (2 vCPU AMD, 1 GiB) e disco SSD Premium de 64 GB (P6): nas
#     750 h/mês e nos 2 discos P6 gratuitos por 12 meses, SE a oferta valer
#     para a assinatura. Fora disso: ~US$ 6/mês (VM) + ~US$ 5/mês (disco);
#   - IP público estático Standard: ~US$ 3,65/mês, SEMPRE cobrado (mesmo com a
#     VM desligada). É o único custo esperado dentro do gratuito.
#
# Rede (grupo de segurança da VM), só o necessário:
#   - 22 (SSH): apenas do seu IP (AZ_MEU_IP);
#   - 1883 (MQTT, sem TLS por enquanto): qualquer origem (o ESP32);
#   - 80 e 443 (Grafana via Caddy/HTTPS): qualquer origem.
# Também libera o IP da VM no firewall do banco.
#
# Usa a sua chave SSH (~/.ssh/id_rsa.pub; criada se não existir).
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/comum.sh"
precisa AZ_GRUPO AZ_REGIAO AZ_VM AZ_VM_TAMANHO AZ_VM_USUARIO AZ_DNS AZ_PG_SERVIDOR AZ_MEU_IP
[[ "$AZ_DNS" =~ ^[a-z][a-z0-9-]{2,61}[a-z0-9]$ ]] || erro "AZ_DNS: só letras minúsculas, números e hífen"

# cloud-init: instala o Docker (pacotes do Ubuntu), cria 1 GiB de swap (a VM
# tem 1 GiB de RAM) e coloca o usuário no grupo docker.
CLOUD_INIT="$(mktemp)"
trap 'rm -f "$CLOUD_INIT"' EXIT
cat > "$CLOUD_INIT" <<EOF
#cloud-config
package_update: true
package_upgrade: true
packages:
  - docker.io
  - docker-compose-v2
swap:
  filename: /swapfile
  size: 1073741824
runcmd:
  - usermod -aG docker $AZ_VM_USUARIO
  - systemctl enable --now docker
EOF

passo "VM $AZ_VM ($AZ_VM_TAMANHO, Ubuntu 22.04, disco 64 GB) - leva uns 3 a 5 min"
# Pode rodar de novo: o que já existe é reaproveitado.
if az vm show --resource-group "$AZ_GRUPO" --name "$AZ_VM" --output none 2>/dev/null; then
  echo "já existe; reaproveitada"
else
  az vm create \
    --resource-group "$AZ_GRUPO" --name "$AZ_VM" --location "$AZ_REGIAO" \
    --image Canonical:0001-com-ubuntu-server-jammy:22_04-lts-gen2:latest \
    --size "$AZ_VM_TAMANHO" \
    --os-disk-size-gb 64 --storage-sku Premium_LRS \
    --admin-username "$AZ_VM_USUARIO" --generate-ssh-keys \
    --public-ip-sku Standard --public-ip-address-allocation static \
    --public-ip-address-dns-name "$AZ_DNS" \
    --nsg-rule NONE \
    --custom-data "$CLOUD_INIT" \
    --output none
fi

NSG="${AZ_VM}NSG"
regra() {  # nome prioridade origem portas...
  local nome="$1" prio="$2" origem="$3"; shift 3
  if az network nsg rule show --resource-group "$AZ_GRUPO" --nsg-name "$NSG" --name "$nome" --output none 2>/dev/null; then
    echo "regra $nome: já existe"; return
  fi
  az network nsg rule create --resource-group "$AZ_GRUPO" --nsg-name "$NSG" \
    --name "$nome" --priority "$prio" --direction Inbound --access Allow --protocol Tcp \
    --source-address-prefixes "$origem" --destination-port-ranges "$@" --output none
  echo "regra $nome: $origem -> $*"
}
passo "Regras de entrada"
regra ssh-meu-ip 100 "$AZ_MEU_IP" 22
regra mqtt 110 Internet 1883
regra grafana-https 120 Internet 80 443

IP_VM="$(az vm show --show-details --resource-group "$AZ_GRUPO" --name "$AZ_VM" --query publicIps --output tsv)"
passo "Liberando a VM ($IP_VM) no firewall do banco"
az postgres flexible-server firewall-rule create --resource-group "$AZ_GRUPO" \
  --server-name "$AZ_PG_SERVIDOR" --name vm-telemetria \
  --start-ip-address "$IP_VM" --end-ip-address "$IP_VM" --output none

echo
echo "VM pronta: $VM_DOMINIO ($IP_VM)."
echo "A instalação do Docker continua na VM por alguns minutos (cloud-init)."
echo "Teste o acesso:  ssh $AZ_VM_USUARIO@$VM_DOMINIO"
echo "  (na primeira vez, confira a impressão digital da chave e responda yes)"
echo "Próximo passo: ./infra/03-preparar-banco.sh"
