# Build the guest ELF, the Renode DPI library, and the Questa work library.
# Paths come from the environment, or from the tools already on PATH:
#   RENODE_DIR   directory that contains renode.exe
#   SOFTCONSOLE_HOME  SoftConsole installation (optional when riscv64-unknown-elf-gcc is on PATH)
#   QUESTA_DIR   directory that contains vsim.exe (optional when vsim is on PATH)
#   VCVARS_BAT   vcvars64.bat (optional when Visual Studio is found with vswhere)
$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Repo = (Resolve-Path (Join-Path $Root '..\..')).Path
$Build = Join-Path $Root 'build'

function Find-OnPath([string]$Name) {
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($cmd) { return $cmd.Source }
    return $null
}

$Renode = $env:RENODE_DIR
if (-not $Renode) {
    $renodeExe = Find-OnPath 'renode.exe'
    if ($renodeExe) { $Renode = Split-Path $renodeExe -Parent }
}
$Il = Join-Path $Renode 'plugins\IntegrationLibrary'
if (-not (Test-Path (Join-Path $Il 'src\renode_dpi.cpp'))) {
    throw "Set RENODE_DIR to the Renode installation, the directory that contains renode.exe."
}

$Gcc = $null
if ($env:SOFTCONSOLE_HOME) {
    $Gcc = Join-Path $env:SOFTCONSOLE_HOME 'riscv-unknown-elf-gcc\bin\riscv64-unknown-elf-gcc.exe'
}
if (-not $Gcc -or -not (Test-Path $Gcc)) { $Gcc = $env:RISCV_GCC }
if (-not $Gcc -or -not (Test-Path $Gcc)) { $Gcc = Find-OnPath 'riscv64-unknown-elf-gcc.exe' }
if (-not $Gcc -or -not (Test-Path $Gcc)) { $Gcc = Find-OnPath 'riscv64-unknown-elf-gcc' }
if (-not $Gcc -or -not (Test-Path $Gcc)) {
    throw "Set SOFTCONSOLE_HOME to the SoftConsole installation, or put riscv64-unknown-elf-gcc on PATH."
}

$Questa = $env:QUESTA_DIR
if (-not $Questa -and $env:MTI_HOME) {
    if (Test-Path (Join-Path $env:MTI_HOME 'vsim.exe')) {
        $Questa = $env:MTI_HOME
    } elseif (Test-Path (Join-Path $env:MTI_HOME 'win64\vsim.exe')) {
        $Questa = Join-Path $env:MTI_HOME 'win64'
    }
}
if ($Questa) { $env:PATH = "$Questa;$env:PATH" }
if (-not (Find-OnPath 'vsim.exe') -and -not (Find-OnPath 'vsim')) {
    throw "Set QUESTA_DIR to the directory that contains vsim.exe, or put vsim on PATH."
}

$Vcvars = $env:VCVARS_BAT
if (-not $Vcvars) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($install) { $Vcvars = Join-Path ($install | Select-Object -First 1) 'VC\Auxiliary\Build\vcvars64.bat' }
    }
}
if (-not $Vcvars -or -not (Test-Path $Vcvars)) {
    throw "Set VCVARS_BAT to vcvars64.bat."
}

New-Item -ItemType Directory -Force -Path $Build | Out-Null

& $Gcc -march=rv32imac -mabi=ilp32 -std=c11 -ffreestanding -fno-builtin -fno-pic -Os -Wall -Wextra `
    "-I$(Join-Path $Repo 'sw')" `
    "-I$(Join-Path $Repo 'sw\no-os')" `
    "-T$(Join-Path $Root 'guest\link.ld')" `
    -nostdlib -nostartfiles `
    -o (Join-Path $Build 'example.elf') `
    (Join-Path $Root 'guest\start.S') `
    (Join-Path $Root 'guest\board.c') `
    (Join-Path $Repo 'sw\no-os\example\main.c') `
    (Join-Path $Repo 'sw\no-os\fds.c')
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& cmd /c "`"$Root\build_dpi.cmd`" `"$Build`" `"$Il`" `"$Vcvars`""
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Push-Location $Build
try {
    if (Test-Path work) { Remove-Item -Recurse -Force work }
    if (Test-Path modelsim.ini) { Remove-Item -Force modelsim.ini }
    & vlib work
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & vcom -2008 (Join-Path $Root 'hdl\odl_regs.vhd')
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & vlog -sv "+incdir+$Il\hdl\includes" `
        "$Il\hdl\renode_pkg.sv" `
        "$Il\hdl\imports\renode_axi_pkg.sv" `
        "$Il\hdl\modules\axi\renode_axi_if.sv" `
        "$Il\hdl\modules\axi\renode_axi_manager.sv" `
        "$Il\hdl\modules\renode.sv" `
        "$Il\hdl\modules\renode_inputs.sv" `
        (Join-Path $Root 'sim\sim.sv')
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
finally {
    Pop-Location
}

Write-Host "built $Build\example.elf"
