#!/usr/bin/env bash
# Monitor serial do ESP32 lido pelo Windows (COM nativa), em vez do usbipd no WSL.
# A passagem USB do usbipd duplica pacotes do CP210x (rajadas de linhas repetidas,
# "vhci_hcd: urb->status -104" no dmesg); a leitura pela COM do Windows nao tem isso.
#
# Uso:  tools/serial-monitor.sh [segundos] [arquivo_de_log]
#   sem argumentos: monitora ate Ctrl+C
# Variaveis: HWID (padrao 10c4:ea60, CP210x), BAUD (padrao 115200), REATTACH (padrao 1)
# Rode como programa (./serial-monitor.sh), não com "." ou "source": dentro do
# seu terminal, o "exit" fecharia o terminal e o trap/set -u ficariam nele.
if [[ "${BASH_SOURCE[0]}" != "$0" ]]; then
    echo "Rode como programa: ${BASH_SOURCE[0]} [segundos] [arquivo_de_log] (sem o '.' ou 'source' na frente)" >&2
    return 1
fi
set -uo pipefail

HWID="${HWID:-10c4:ea60}"
BAUD="${BAUD:-115200}"
REATTACH="${REATTACH:-1}"
SECONDS_ARG="${1:-0}"
LOG="${2:-}"
USBIPD="usbipd.exe"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

line="$("$USBIPD" list 2>/dev/null | tr -d '\r' | grep -i "$HWID" | head -1)"
if [[ -z "$line" ]]; then
    echo "Placa ($HWID) nao encontrada no 'usbipd list'." >&2; exit 1
fi
com="$(grep -oE 'COM[0-9]+' <<<"$line" | head -1)"
if [[ -z "$com" ]]; then
    echo "Nao achei a porta COM da placa em: $line" >&2; exit 1
fi

was_attached=0
if grep -q "Attached" <<<"$line"; then
    was_attached=1
    echo "[monitor] liberando a placa do WSL (usbipd detach)..." >&2
    "$USBIPD" detach --hardware-id "$HWID" || exit 1
    sleep 2
fi

reattach() {
    if [[ "$REATTACH" == "1" && "$was_attached" == "1" ]]; then
        echo "[monitor] devolvendo a placa ao WSL (usbipd attach)..." >&2
        "$USBIPD" attach --wsl --hardware-id "$HWID" >/dev/null 2>&1 \
            || echo "[monitor] falhou; rode: usbipd.exe attach --wsl --hardware-id $HWID" >&2
    fi
}
trap reattach EXIT

ps1="$(wslpath -w "$HERE/serial-monitor.ps1")"
echo "[monitor] lendo $com a $BAUD bps pelo Windows (Ctrl+C para sair)" >&2
cmd=(powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$ps1" -Port "$com" -Baud "$BAUD" -Seconds "$SECONDS_ARG")
if [[ -n "$LOG" ]]; then
    "${cmd[@]}" | tr -d '\r' | tee "$LOG"
else
    "${cmd[@]}" | tr -d '\r'
fi
