# Broker MQTT (Mosquitto)

Configuração do Mosquitto `2.0.20` usada pelo `../docker-compose.yml`.

- `mosquitto.conf`: listener na porta 1883, **sem acesso anônimo**, persistência
  e log no stdout.
- `entrypoint.sh`: a cada inicialização, gera o arquivo de senhas e a ACL a partir
  das variáveis do `../.env` (nenhuma senha fica versionada) e inicia o broker.
- `expor-broker-windows.ps1`: expõe a porta 1883 na rede local quando o Docker
  roda dentro do WSL2 (ver abaixo).

## Usuários e ACL

| Usuário (`.env`) | Permissão |
|---|---|
| `MQTT_DEVICE_USER` (nó sensor) | publica só em `<prefixo>/<client_id>/state`, `<prefixo>/<client_id>/status`, `<prefixo>/<client_id>-deadband/state` e `<prefixo>/<client_id>-sdt/state` |
| `MQTT_BACKEND_USER` (backend) | lê `<prefixo>/#` |

O firmware usa o id do dispositivo como `client_id`. Assim, um nó não consegue
publicar em nome de outro: o broker descarta a mensagem em silêncio (no MQTT
3.1.1 não há aviso de erro para quem publica).

## Acesso pela rede com WSL2

O WSL2 em modo NAT só encaminha portas para o `localhost` do Windows. Para o
ESP32 alcançar o broker pelo IP do PC, rode no PowerShell **como administrador**:

```powershell
powershell -ExecutionPolicy Bypass -File \\wsl.localhost\<distro>\<pasta do repositório>\mqtt\expor-broker-windows.ps1
```

O script cria um `netsh interface portproxy` da porta 1883 do Windows para o IP
do WSL e uma regra de entrada no firewall (só para redes **privadas**). O IP do
WSL muda quando o WSL ou o Windows reinicia: rode o script de novo nesse caso.
Para desfazer, use o parâmetro `-Remover`.
