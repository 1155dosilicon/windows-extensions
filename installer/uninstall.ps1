# Remove os monitores (CPU, GPU, RAM, disco e rede). Fica no pacote e também na pasta instalada
# (é o que Configurações → Aplicativos instalados → Desinstalar executa).
#   Desinstalar.cmd           remove programas, início automático e a entrada em Aplicativos
#   .\uninstall.ps1 -Purge    também apaga as preferências salvas
param([switch]$Purge)
$dst = Join-Path $env:LOCALAPPDATA 'Programs\1155dosilicon'
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$uninstKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\1155dosilicon.monitores'
$apps = 'gpu-monitor', 'cpu-monitor', 'ram-monitor', 'disk-monitor', 'net-monitor'

# Este script pode estar rodando de dentro de $dst: sai dela para poder apagá-la.
Set-Location $env:TEMP

# Com um PawnIO antigo o cpu-monitor roda elevado: se o encerramento comum falhar, eleva só o taskkill.
foreach ($p in @(Get-Process $apps -ErrorAction SilentlyContinue)) {
    try { Stop-Process -Id $p.Id -Force -ErrorAction Stop }
    catch {
        try { Start-Process taskkill -ArgumentList "/F /PID $($p.Id)" -Verb RunAs -WindowStyle Hidden -Wait } catch {}
    }
}
Start-Sleep -Milliseconds 500
foreach ($app in $apps) {
    Remove-ItemProperty $run "1155dosilicon.$app" -ErrorAction SilentlyContinue
}
Remove-Item $dst -Recurse -Force -ErrorAction SilentlyContinue
if ($Purge) { Remove-Item 'HKCU:\Software\1155dosilicon' -Recurse -Force -ErrorAction SilentlyContinue }

# Só diz que removeu se removeu mesmo.
$left = @(Get-Process $apps -ErrorAction SilentlyContinue)
if ($left -or (Test-Path $dst)) {
    if ($left) { Write-Host "Ainda em execução: $(($left | ForEach-Object { "$($_.Name) ($($_.Id))" }) -join ', ')" }
    if (Test-Path $dst) { Write-Host "A pasta $dst não foi apagada." }
    Write-Host 'Remoção incompleta. Feche os monitores pelo menu (Sair) e rode de novo.'
    exit 1
}
Remove-Item $uninstKey -Recurse -Force -ErrorAction SilentlyContinue
Write-Host 'Removido.'
