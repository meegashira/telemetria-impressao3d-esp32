# Expõe na rede local a porta 1883 do broker que roda no Docker dentro do WSL2,
# para o ESP32 conseguir conectar pelo IP do PC.
#
# Necessário porque o WSL2 em modo NAT só encaminha portas para o localhost do
# Windows, não para a rede. Rodar no PowerShell COMO ADMINISTRADOR:
#
#   powershell -ExecutionPolicy Bypass -File expor-broker-windows.ps1
#   powershell -ExecutionPolicy Bypass -File expor-broker-windows.ps1 -Remover
#
# O IP interno do WSL muda a cada reinício do WSL/Windows: rode de novo depois
# de reiniciar.

param([switch]$Remover)

$porta = 1883
$regra = "TCC MQTT $porta"

if ($Remover) {
    netsh interface portproxy delete v4tov4 listenaddress=0.0.0.0 listenport=$porta | Out-Null
    Remove-NetFirewallRule -DisplayName $regra -ErrorAction SilentlyContinue
    Write-Host "Encaminhamento e regra de firewall removidos."
    exit 0
}

# Primeiro IP do WSL (o da interface eth0).
$ipWsl = (wsl.exe hostname -I).Trim().Split(" ")[0]
if (-not $ipWsl) { throw "Não foi possível obter o IP do WSL. O WSL está rodando?" }

netsh interface portproxy delete v4tov4 listenaddress=0.0.0.0 listenport=$porta 2>$null | Out-Null
netsh interface portproxy add v4tov4 listenaddress=0.0.0.0 listenport=$porta connectaddress=$ipWsl connectport=$porta

if (-not (Get-NetFirewallRule -DisplayName $regra -ErrorAction SilentlyContinue)) {
    # Só redes privadas: a porta não fica aberta em Wi-Fi público.
    New-NetFirewallRule -DisplayName $regra -Direction Inbound -Protocol TCP `
        -LocalPort $porta -Action Allow -Profile Private | Out-Null
}

Write-Host "Porta $porta do Windows encaminhada para o WSL ($ipWsl)."

$publicas = Get-NetConnectionProfile | Where-Object { $_.NetworkCategory -eq "Public" }
foreach ($rede in $publicas) {
    Write-Warning ("A rede '$($rede.InterfaceAlias)' está como Pública: a regra de firewall não vale nela. " +
        "Se for a sua rede de casa, mude para Privada (Configurações > Rede e Internet > Wi-Fi > " +
        "propriedades da rede > Rede privada).")
}
Write-Host "IPs deste PC na rede (use no MQTT_BROKER_URI do firmware):"
Get-NetIPAddress -AddressFamily IPv4 |
    Where-Object { $_.InterfaceAlias -notmatch "vEthernet|Loopback" -and $_.IPAddress -notlike "169.254.*" } |
    ForEach-Object { Write-Host "  $($_.InterfaceAlias): $($_.IPAddress)" }
