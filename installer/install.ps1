# Instala os monitores (CPU, GPU, RAM, disco e rede) para o usuário atual e inicia todos.
# Roda a partir da pasta do pacote (dist\Monitores-<versão>), gerada pelo build.bat.
#   Instalar.cmd             instala, ativa o início automático e abre
#   .\install.ps1 -NoAutostart
param([switch]$NoAutostart)
$ErrorActionPreference = 'Stop'
$src = $PSScriptRoot
$dst = Join-Path $env:LOCALAPPDATA 'Programs\1155dosilicon'
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$uninstKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\1155dosilicon.monitores'
$apps = 'gpu-monitor', 'cpu-monitor', 'ram-monitor', 'disk-monitor', 'net-monitor'
$files = @($apps | ForEach-Object { "$_.exe" }) + 'IntelMSR.bin', 'IntelMSR-LICENCA.txt', 'uninstall.ps1', 'VERSION'

foreach ($f in $files) {
    if (-not (Test-Path (Join-Path $src $f))) {
        throw "Arquivo ausente no pacote: $f. Gere o pacote com o build.bat e rode o Instalar.cmd de dentro de dist\."
    }
}
$version = (Get-Content (Join-Path $src 'VERSION') -TotalCount 1).Trim()

$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)

# Com um PawnIO antigo o cpu-monitor roda elevado, e um PowerShell comum não consegue encerrá-lo:
# nesse caso só o taskkill é elevado.
foreach ($p in @(Get-Process $apps -ErrorAction SilentlyContinue)) {
    try { Stop-Process -Id $p.Id -Force -ErrorAction Stop }
    catch { Start-Process taskkill -ArgumentList "/F /PID $($p.Id)" -Verb RunAs -WindowStyle Hidden -Wait }
}
Start-Sleep -Milliseconds 500
if (Get-Process $apps -ErrorAction SilentlyContinue) {
    throw 'Não foi possível encerrar os monitores em execução. Feche-os pelo menu (Sair) e rode de novo.'
}

New-Item -ItemType Directory -Force $dst | Out-Null
Copy-Item ($files | ForEach-Object { Join-Path $src $_ }) $dst -Force
# Arquivos extraídos de um .zip baixado vêm marcados como "da internet" (Mark of the Web),
# e o Windows mostraria um aviso de segurança a cada logon. Tira a marca da cópia instalada.
Get-ChildItem $dst -File | Unblock-File

# Entrada em Configurações → Aplicativos → Aplicativos instalados (com "Desinstalar").
$size = [int]((Get-ChildItem $dst | Measure-Object Length -Sum).Sum / 1KB)
New-Item $uninstKey -Force | Out-Null
$uninstall = "powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$dst\uninstall.ps1`""
@{
    DisplayName          = 'Monitores de CPU, GPU, RAM, disco e rede'
    DisplayVersion       = $version
    Publisher            = '1155dosilicon'
    InstallLocation      = $dst
    UninstallString      = $uninstall
    QuietUninstallString = $uninstall
}.GetEnumerator() | ForEach-Object { Set-ItemProperty $uninstKey $_.Key $_.Value }
Set-ItemProperty $uninstKey EstimatedSize $size -Type DWord
Set-ItemProperty $uninstKey NoModify 1 -Type DWord
Set-ItemProperty $uninstKey NoRepair 1 -Type DWord

foreach ($app in $apps) {
    $exe = Join-Path $dst "$app.exe"
    if (-not $NoAutostart) {
        Set-ItemProperty $run "1155dosilicon.$app" "`"$exe`""
    }
    # De um PowerShell elevado, abre pelo Explorer para o programa nascer sem elevação,
    # como no logon (o cpu-monitor se eleva sozinho quando o PawnIO está instalado).
    if ($admin) { Start-Process explorer.exe "`"$exe`"" } else { Start-Process $exe }
}

# Windows 11: ícones novos vão para a área oculta (^). Promove todos para a barra.
# O Windows também guarda o tooltip do primeiro aparecimento (InitialTooltip) como nome do ícone em
# Configurações → Barra de tarefas → Outros ícones da bandeja, e não o atualiza mais. Até a 1.1.0
# ficava ali a mensagem de falha da inicialização: grava o nome do monitor (o MonDesc.label).
$labels = @{ 'cpu-monitor' = 'CPU'; 'gpu-monitor' = 'GPU'; 'ram-monitor' = 'RAM'; 'disk-monitor' = 'Disco'; 'net-monitor' = 'Rede' }
Start-Sleep 2
Get-ChildItem 'HKCU:\Control Panel\NotifyIconSettings' -ErrorAction SilentlyContinue | ForEach-Object {
    $p = Get-ItemProperty $_.PSPath
    if ($p.ExecutablePath -like "$dst\*-monitor.exe") {
        Set-ItemProperty $_.PSPath IsPromoted 1 -Type DWord
        $label = $labels[[IO.Path]::GetFileNameWithoutExtension($p.ExecutablePath)]
        if ($label) { Set-ItemProperty $_.PSPath InitialTooltip $label }
    }
}

Write-Host "Monitores de CPU, GPU, RAM, disco e rede $version instalados em $dst"
if (-not (Test-Path "$env:ProgramFiles\PawnIO\PawnIOLib.dll")) {
    Write-Host 'Dica: instale o PawnIO (https://pawnio.eu) para temperatura, energia e clock real da CPU.'
}
Write-Host 'Se algum ícone ainda estiver na área oculta (^), arraste-o para a barra.'
