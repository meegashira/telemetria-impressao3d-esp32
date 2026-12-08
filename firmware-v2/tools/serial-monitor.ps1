# Monitor serial nativo do Windows (sem usbipd), usado por serial-monitor.sh.
# Abre a porta com DTR/RTS desligados para nao reiniciar o ESP32.
param(
    [string]$Port = 'COM7',
    [int]$Baud = 115200,
    [int]$Seconds = 0   # 0 = ate Ctrl+C
)
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, 'None', 8, 'One'
$sp.DtrEnable = $false
$sp.RtsEnable = $false
$sp.Encoding = [System.Text.Encoding]::UTF8
$sp.NewLine = "`n"
$sp.ReadTimeout = 500
$sp.Open()
$sw = [Diagnostics.Stopwatch]::StartNew()
try {
    while ($Seconds -eq 0 -or $sw.Elapsed.TotalSeconds -lt $Seconds) {
        try { $line = $sp.ReadLine() } catch [TimeoutException] { continue }
        [Console]::Out.WriteLine($line.TrimEnd("`r"))
        [Console]::Out.Flush()
    }
} finally {
    $sp.Close()
}
