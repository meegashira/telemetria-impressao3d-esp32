#!/usr/bin/env bash
# Passo 1: grupo de recursos e banco PostgreSQL Flexible Server com TimescaleDB.
#
#   ./infra/01-criar-banco.sh
#
# CUSTO: Burstable B1ms + 32 GB de armazenamento + 32 GB de backup estão nas
# 750 h/mês gratuitas por 12 meses, SE a oferta valer para a assinatura
# (confira em Assinaturas > Serviços gratuitos). Fora disso: ~US$ 13/mês de
# computação + ~US$ 4/mês de armazenamento. O servidor cobra enquanto existir
# ligado; parado, cobra só o armazenamento (e religa sozinho após 7 dias).
#
# - PostgreSQL 16 (nunca 17: incompatibilidade conhecida com TimescaleDB no
#   Azure Flexible Server);
# - armazenamento de 32 GB. Os padrões da CLI já são os do gratuito: sem
#   crescimento automático do disco, sem alta disponibilidade, sem backup
#   geo-redundante, backup por 7 dias. Não passamos essas opções porque os
#   nomes mudam entre versões da CLI (--high-availability virou
#   --zonal-resiliency); o fim do script mostra os valores criados;
# - acesso público só para o IP do AZ_MEU_IP (a VM é liberada no passo 2);
# - TimescaleDB liberado (azure.extensions) e pré-carregado
#   (shared_preload_libraries), seguido de um reinício do servidor.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/comum.sh"
precisa AZ_GRUPO AZ_REGIAO AZ_PG_SERVIDOR AZ_PG_SENHA AZ_MEU_IP POSTGRES_USER POSTGRES_DB
[[ "$AZ_PG_SENHA" =~ ^[A-Za-z0-9]{16,}$ ]] || erro "AZ_PG_SENHA: use 16+ letras/números (openssl rand -hex 16)"

passo "Grupo de recursos $AZ_GRUPO"
# Se já existir (mesmo criado em outra região), é reaproveitado: a região do
# grupo só guarda metadados e não limita a dos recursos.
if [[ "$(az group exists --name "$AZ_GRUPO")" == "true" ]]; then
  echo "já existe; reaproveitado"
else
  az group create --name "$AZ_GRUPO" --location "$AZ_REGIAO" --output none
fi

passo "Servidor $AZ_PG_SERVIDOR (PG 16, B1ms, 32 GB) - leva uns 5 a 10 min"
# Pode rodar de novo: o que já existe é reaproveitado.
if az postgres flexible-server show --resource-group "$AZ_GRUPO" --name "$AZ_PG_SERVIDOR" --output none 2>/dev/null; then
  echo "já existe; reaproveitado"
else
  az postgres flexible-server create \
    --resource-group "$AZ_GRUPO" --name "$AZ_PG_SERVIDOR" --location "$AZ_REGIAO" \
    --version 16 --tier Burstable --sku-name Standard_B1ms \
    --storage-size 32 \
    --admin-user "$POSTGRES_USER" --admin-password "$AZ_PG_SENHA" \
    --public-access "$AZ_MEU_IP" \
    --yes --output none
fi

# O banco é criado à parte: nas versões novas da CLI, --database-name no
# "create" só vale para clusters elásticos.
passo "Banco $POSTGRES_DB"
if az postgres flexible-server db show --resource-group "$AZ_GRUPO" \
     --server-name "$AZ_PG_SERVIDOR" --name "$POSTGRES_DB" --output none 2>/dev/null; then
  echo "já existe; reaproveitado"
else
  az postgres flexible-server db create --resource-group "$AZ_GRUPO" \
    --server-name "$AZ_PG_SERVIDOR" --name "$POSTGRES_DB" --output none
fi

# Acrescenta o TimescaleDB a um parâmetro de lista sem apagar o que já existe.
acrescentar() {
  local nome="$1" atual novo
  atual="$(az postgres flexible-server parameter show --resource-group "$AZ_GRUPO" \
             --server-name "$AZ_PG_SERVIDOR" --name "$nome" --query value --output tsv)"
  case ",${atual,,}," in
    *,timescaledb,*) echo "$nome já contém timescaledb"; return ;;
  esac
  novo="${atual:+$atual,}timescaledb"
  az postgres flexible-server parameter set --resource-group "$AZ_GRUPO" \
    --server-name "$AZ_PG_SERVIDOR" --name "$nome" --value "$novo" --output none
  echo "$nome = $novo"
}

passo "Liberando o TimescaleDB"
acrescentar azure.extensions
acrescentar shared_preload_libraries

passo "Reiniciando o servidor (necessário para o shared_preload_libraries)"
az postgres flexible-server restart --resource-group "$AZ_GRUPO" --name "$AZ_PG_SERVIDOR" --output none

passo "Conferência do servidor criado"
az postgres flexible-server show --resource-group "$AZ_GRUPO" --name "$AZ_PG_SERVIDOR" \
  --query "{versao:version, sku:sku.name, disco_gb:storage.storageSizeGb, crescimento_auto:storage.autoGrow, alta_disp:highAvailability.mode, backup_dias:backup.backupRetentionDays, backup_geo:backup.geoRedundantBackup}" \
  --output table
echo "(esperado: 16, Standard_B1ms, 32, Disabled, Disabled, 7, Disabled)"

echo
echo "Banco pronto: $PG_HOST (usuário $POSTGRES_USER, banco $POSTGRES_DB)."
echo "Próximo passo: ./infra/02-criar-vm.sh"
