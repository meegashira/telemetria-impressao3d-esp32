# Funções comuns dos scripts de infra/ (carregado com "source", não rode).
#
# Lê .env (senhas do sistema, as mesmas do PC) e infra/azure.env (nomes dos
# recursos do Azure e a senha do administrador do banco). Nenhum script imprime
# senhas.

INFRA_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC_DIR="$(dirname "$INFRA_DIR")"

erro() { echo "ERRO: $*" >&2; exit 1; }
passo() { printf '\n==> %s\n' "$*"; }

[[ -f "$SRC_DIR/.env" ]] || erro "falta .env (copie de .env.example)"
[[ -f "$INFRA_DIR/azure.env" ]] || erro "falta infra/azure.env (copie de infra/azure.env.example e preencha)"
set -a
# shellcheck disable=SC1091
source "$SRC_DIR/.env"
# shellcheck disable=SC1091
source "$INFRA_DIR/azure.env"
set +a

# Confere se as variáveis estão preenchidas: precisa NOME1 NOME2 ...
precisa() {
  local v
  for v in "$@"; do
    [[ -n "${!v:-}" ]] || erro "preencha $v (infra/azure.env ou .env)"
  done
}

# Endereços derivados dos nomes.
PG_HOST="${AZ_PG_SERVIDOR:-}.postgres.database.azure.com"
PG_SSLMODE_AZ=require
# Só para testar os passos 3 e 5 contra um banco descartável na rede do
# Compose (ver infra/README.md): INFRA_TESTE_HOST=<contêiner>. Também pula
# a parada do backend local e a confirmação do passo 5.
if [[ -n "${INFRA_TESTE_HOST:-}" ]]; then
  PG_HOST="$INFRA_TESTE_HOST"
  PG_SSLMODE_AZ=disable
fi
VM_DOMINIO="${AZ_DNS:-}.${AZ_REGIAO:-}.cloudapp.azure.com"

# psql no banco do Azure, usando o cliente do contêiner local "db" (já tem
# psql 16; nada a instalar). A senha vai por variável de ambiente, não na
# linha de comando. Precisa do contêiner db rodando e do seu IP liberado no
# firewall do banco (feito por 01-criar-banco.sh).
psql_azure() {
  PGPASSWORD="$AZ_PG_SENHA" docker exec -i \
    -e PGPASSWORD -e PGHOST="$PG_HOST" -e PGSSLMODE="$PG_SSLMODE_AZ" \
    -e PGUSER="$POSTGRES_USER" -e PGDATABASE="$POSTGRES_DB" \
    db psql -X -v ON_ERROR_STOP=1 "$@"
}

# psql no banco local (PC).
psql_local() {
  docker exec -i db psql -X -v ON_ERROR_STOP=1 -U "$POSTGRES_USER" -d "$POSTGRES_DB" "$@"
}

# Comando na VM por SSH.
ssh_vm() {
  ssh "$AZ_VM_USUARIO@$VM_DOMINIO" "$@"
}
