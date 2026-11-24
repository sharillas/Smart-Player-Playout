<#
.SYNOPSIS
  Prepara (e repõe) um PC para correr shows com o Smart Player: sem reinícios do Windows Update,
  sem suspensão, sem protetor de ecrã e sem o antivírus a vigiar os ficheiros de media.

.DESCRIPTION
  -Enable   Aplica o "modo show". Guarda os valores anteriores em
            %ProgramData%\SmartPlayer\show-mode-backup.json (precisa de administrador).
  -Disable  Repõe exatamente o que o -Enable alterou (precisa de administrador).
  -Status   Só lê: mostra o valor atual de cada ponto e se está no estado "modo show".

  -DisableUpdates   (com -Enable) desliga por completo o Windows Update. O PC deixa de receber
                    correções de segurança até correr -Disable. Pede confirmação.
  -MediaFolder      (com -Enable) pasta de media a excluir da análise do antivírus.
  -AppFolder        pasta do Smart Player a excluir do antivírus (por omissão, a pasta acima de scripts\).

  Tudo é reversível. Este script nunca altera a BIOS nem o início de sessão automático
  (ver docs\SHOW-PC.md).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File show-mode.ps1 -Status
  powershell -ExecutionPolicy Bypass -File show-mode.ps1 -Enable -MediaFolder D:\Shows
  powershell -ExecutionPolicy Bypass -File show-mode.ps1 -Disable
#>
[CmdletBinding()]
param(
    [switch]$Enable,
    [switch]$Disable,
    [switch]$Status,
    [switch]$DisableUpdates,
    [string]$MediaFolder,
    [string]$AppFolder
)

$ErrorActionPreference = 'Stop'
$BackupDir = Join-Path $env:ProgramData 'SmartPlayer'
$BackupFile = Join-Path $BackupDir 'show-mode-backup.json'
$SchemeName = 'Smart Player Show'
$WuPolicy = 'HKLM:\SOFTWARE\Policies\Microsoft\Windows\WindowsUpdate\AU'
$PowerKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power'
$SystemPolicy = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Policies\System'

# Cada ponto de registo: caminho, nome, valor do modo show, tipo, e se só entra com -DisableUpdates.
$RegTargets = @(
    @{ Path = $WuPolicy; Name = 'NoAutoRebootWithLoggedOnUsers'; Value = 1; Kind = 'DWord'; OnlyWithDisableUpdates = $false; Label = 'Windows Update: não reiniciar com sessão iniciada' }
    @{ Path = $WuPolicy; Name = 'AUOptions'; Value = 2; Kind = 'DWord'; OnlyWithDisableUpdates = $false; Label = 'Windows Update: avisar antes de descarregar/instalar' }
    @{ Path = $WuPolicy; Name = 'NoAutoUpdate'; Value = 1; Kind = 'DWord'; OnlyWithDisableUpdates = $true; Label = 'Windows Update: desligado (só com -DisableUpdates)' }
    @{ Path = $PowerKey; Name = 'HiberbootEnabled'; Value = 0; Kind = 'DWord'; OnlyWithDisableUpdates = $false; Label = 'Energia: arranque rápido desligado' }
    @{ Path = 'HKCU:\Control Panel\Desktop'; Name = 'ScreenSaveActive'; Value = '0'; Kind = 'String'; OnlyWithDisableUpdates = $false; Label = 'Protetor de ecrã desligado' }
    @{ Path = $SystemPolicy; Name = 'InactivityTimeoutSecs'; Value = 0; Kind = 'DWord'; OnlyWithDisableUpdates = $false; Label = 'Bloqueio por inatividade desligado' }
)

function Test-Admin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    (New-Object Security.Principal.WindowsPrincipal($id)).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Get-RegState($Path, $Name) {
    $o = [ordered]@{ path = $Path; name = $Name; exists = $false; value = $null; kind = $null }
    if (Test-Path -LiteralPath $Path) {
        $k = Get-Item -LiteralPath $Path
        if ($k.GetValueNames() -contains $Name) {
            $o.exists = $true
            $o.value = $k.GetValue($Name)
            $o.kind = $k.GetValueKind($Name).ToString()
        }
    }
    $o
}

function Set-Reg($Path, $Name, $Value, $Kind) {
    if (-not (Test-Path -LiteralPath $Path)) { New-Item -Path $Path -Force | Out-Null }
    New-ItemProperty -LiteralPath $Path -Name $Name -Value $Value -PropertyType $Kind -Force | Out-Null
}

function Restore-Reg($e) {
    if ($e.exists) { Set-Reg $e.path $e.name $e.value $e.kind }
    else { Remove-ItemProperty -LiteralPath $e.path -Name $e.name -ErrorAction SilentlyContinue }
}

function Get-Guid($text) {
    $m = [regex]::Match(($text | Out-String), '[0-9a-fA-F]{8}-(?:[0-9a-fA-F]{4}-){3}[0-9a-fA-F]{12}')
    if ($m.Success) { $m.Value } else { $null }
}

function Get-HibernateEnabled {
    $v = Get-RegState 'HKLM:\SYSTEM\CurrentControlSet\Control\Power' 'HibernateEnabled'
    if ($v.exists) { [int]$v.value } else { 0 }
}

function Save-Backup($b) {
    New-Item -ItemType Directory -Force -Path $BackupDir | Out-Null
    [IO.File]::WriteAllText($BackupFile, ($b | ConvertTo-Json -Depth 6), (New-Object Text.UTF8Encoding $false))
}

function Show-Status {
    Write-Output 'Modo show do PC (Smart Player)'
    Write-Output ('  Cópia de segurança do script: ' + $(if (Test-Path $BackupFile) { 'EXISTE (modo show ativado por este script)' } else { 'não existe' }))
    foreach ($t in $RegTargets) {
        $s = Get-RegState $t.Path $t.Name
        $cur = if ($s.exists) { "$($s.value)" } else { '(não definido)' }
        $on = $s.exists -and ("$($s.value)" -eq "$($t.Value)")
        Write-Output ('  [{0}] {1}: {2}' -f $(if ($on) { 'modo show' } else { 'normal   ' }), $t.Label, $cur)
    }
    $scheme = (& powercfg /getactivescheme) | Out-String
    Write-Output ('  Plano de energia ativo: ' + $scheme.Trim())
    Write-Output ('  Hibernação: ' + $(if ((Get-HibernateEnabled) -eq 1) { 'ligada' } else { 'desligada' }))
    $wu = Get-Service -Name wuauserv -ErrorAction SilentlyContinue
    if ($wu) { Write-Output ("  Serviço Windows Update: arranque $($wu.StartType), estado $($wu.Status)") }
    try {
        $mp = Get-MpPreference
        Write-Output ('  Exclusões do antivírus: ' + $(if ($mp.ExclusionPath) { ($mp.ExclusionPath -join '; ') } else { '(nenhuma)' }))
    } catch { Write-Output '  Antivírus: não foi possível ler (Defender desligado ou outro antivírus).' }
}

function Enable-ShowMode {
    if (-not (Test-Admin)) { throw 'O -Enable precisa de uma PowerShell de administrador.' }
    if (Test-Path $BackupFile) { throw "O modo show já está ativo (existe $BackupFile). Corra -Disable primeiro." }

    if ($DisableUpdates) {
        Write-Warning 'Vai desligar o Windows Update: o PC deixa de receber correções de segurança até correr -Disable.'
        if ((Read-Host 'Escreva SIM para continuar') -ne 'SIM') { throw 'Cancelado.' }
    }

    $backup = [ordered]@{
        created = (Get-Date).ToString('s'); disableUpdates = [bool]$DisableUpdates
        registry = @(); activeScheme = $null; showScheme = $null; hibernate = $null
        wuauserv = $null; defenderPaths = @()
    }
    foreach ($t in $RegTargets) { $backup.registry += , (Get-RegState $t.Path $t.Name) }
    $backup.activeScheme = Get-Guid (& powercfg /getactivescheme)
    $backup.hibernate = Get-HibernateEnabled
    if ($DisableUpdates) {
        $wu = Get-Service -Name wuauserv
        $backup.wuauserv = $wu.StartType.ToString()
    }
    Save-Backup $backup   # primeiro a cópia, depois as alterações: nada fica por repor

    foreach ($t in $RegTargets) {
        if ($t.OnlyWithDisableUpdates -and -not $DisableUpdates) { continue }
        Set-Reg $t.Path $t.Name $t.Value $t.Kind
    }

    # Energia: um plano próprio (cópia de "Alto desempenho"); o plano do utilizador não é tocado.
    $dup = Get-Guid (& powercfg /duplicatescheme SCHEME_MIN)
    if ($dup) {
        $backup.showScheme = $dup
        Save-Backup $backup
        & powercfg /changename $dup $SchemeName | Out-Null
        & powercfg /setactive $dup | Out-Null
        foreach ($c in 'standby-timeout-ac', 'monitor-timeout-ac', 'disk-timeout-ac') { & powercfg /change $c 0 | Out-Null }
    } else { Write-Warning 'Não consegui criar o plano de energia; ficou o atual.' }
    & powercfg /hibernate off | Out-Null

    if ($DisableUpdates) {
        Stop-Service -Name wuauserv -Force -ErrorAction SilentlyContinue
        Set-Service -Name wuauserv -StartupType Disabled
    }

    # Antivírus (Defender): exclusões só do que ainda não estava excluído.
    try {
        $existing = @((Get-MpPreference).ExclusionPath)
        $paths = @()
        $app = if ($AppFolder) { $AppFolder } else { Split-Path -Parent $PSScriptRoot }
        foreach ($p in @($app, $MediaFolder)) {
            if ($p -and (Test-Path $p) -and ($existing -notcontains $p)) { Add-MpPreference -ExclusionPath $p; $paths += $p }
        }
        $backup.defenderPaths = $paths
        Save-Backup $backup
    } catch { Write-Warning 'Antivírus: não foi possível adicionar exclusões (Defender desligado ou outro antivírus).' }

    Write-Output 'Modo show ativado. Para repor: show-mode.ps1 -Disable'
    Write-Output 'Falta o que o software não pode fazer: BIOS e início de sessão automático (docs\SHOW-PC.md).'
}

function Disable-ShowMode {
    if (-not (Test-Admin)) { throw 'O -Disable precisa de uma PowerShell de administrador.' }
    if (-not (Test-Path $BackupFile)) { Write-Output 'Nada para repor: este script não tem o modo show ativo.'; return }
    $b = Get-Content -Raw -Encoding UTF8 $BackupFile | ConvertFrom-Json

    foreach ($e in $b.registry) { Restore-Reg $e }

    if ($b.activeScheme) { & powercfg /setactive $b.activeScheme | Out-Null }
    if ($b.showScheme) { & powercfg /delete $b.showScheme | Out-Null }
    if ([int]$b.hibernate -eq 1) { & powercfg /hibernate on | Out-Null }

    if ($b.wuauserv) {
        Set-Service -Name wuauserv -StartupType $b.wuauserv
        if ($b.wuauserv -ne 'Disabled') { Start-Service -Name wuauserv -ErrorAction SilentlyContinue }
    }

    foreach ($p in @($b.defenderPaths)) {
        if ($p) { try { Remove-MpPreference -ExclusionPath $p } catch { Write-Warning "Não consegui remover a exclusão $p" } }
    }

    Remove-Item $BackupFile -Force
    Write-Output 'Modo show desativado: valores anteriores repostos.'
}

$modes = @($Enable, $Disable, $Status) | Where-Object { $_ }
if ($modes.Count -ne 1) {
    Write-Output 'Uso: show-mode.ps1 -Enable [-DisableUpdates] [-MediaFolder <pasta>] | -Disable | -Status'
    exit 2
}
if ($Status) { Show-Status }
elseif ($Enable) { Enable-ShowMode }
else { Disable-ShowMode }
