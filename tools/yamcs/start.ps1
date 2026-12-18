# Start the OpenDelivery Yamcs lab with wslc.
# Pulls yamcs/example-cfdp-udp and publishes the UI and the Yamcs UDP receive
# port. The fdsd listen port is not published. Yamcs sends to the host instead.
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

$Image = "yamcs/example-cfdp-udp:5.13.0"
$Container = "opendelivery-yamcs"
$UiPort = 8092
$Template = Join-Path $PSScriptRoot "etc\yamcs.cfdp.yaml"
$RunDir = Join-Path $PSScriptRoot "run"
$Generated = Join-Path $RunDir "yamcs.cfdp.yaml"

function Invoke-Wslc {
    & wslc @args
    if ($LASTEXITCODE -ne 0) {
        throw "wslc $($args[0]) failed with exit code $LASTEXITCODE"
    }
}

function Get-CfdpHostIp {
    # fdsd runs in Fedora WSL, so Yamcs must send to that address.
    $fedora = wsl -d Fedora -e hostname -I 2>$null
    if ($LASTEXITCODE -eq 0 -and $fedora) {
        $addr = ($fedora -split '\s+' | Where-Object { $_ -and $_ -notmatch '^127\.' } | Select-Object -First 1)
        if ($addr) { return $addr.Trim() }
    }

    $wsl = Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue |
        Where-Object {
            $_.InterfaceAlias -like "vEthernet (WSL*" -and
            $_.IPAddress -notmatch "^127\."
        } |
        Select-Object -First 1 -ExpandProperty IPAddress
    if ($wsl) { return $wsl }

    $lan = Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue |
        Where-Object {
            $_.IPAddress -notmatch "^127\." -and
            $_.InterfaceAlias -notmatch "vEthernet|Loopback"
        } |
        Select-Object -First 1 -ExpandProperty IPAddress
    if ($lan) { return $lan }

    throw "Could not detect the host IP Yamcs should send CFDP to. Pass it as the first argument."
}

if (-not (Get-Command wslc -ErrorAction SilentlyContinue)) {
    throw "wslc was not found. WSL Containers need WSL 2.9.3 or newer."
}
if (-not (Test-Path $Template)) {
    throw "Missing $Template"
}

$hostIp = $args[0]
if (-not $hostIp) { $hostIp = Get-CfdpHostIp }

New-Item -ItemType Directory -Path $RunDir -Force | Out-Null
$yaml = Get-Content -Raw $Template
$yaml = $yaml.Replace("__CFDP_HOST_IP__", $hostIp)
$utf8 = New-Object System.Text.UTF8Encoding $false
[System.IO.File]::WriteAllText($Generated, $yaml, $utf8)
[System.IO.File]::WriteAllText((Join-Path $RunDir "host-ip.txt"), $hostIp + "`n", $utf8)

Write-Host "Pulling $Image"
Invoke-Wslc pull $Image

$names = wslc container list --all
if ($names -match $Container) {
    Write-Host "Replacing the existing $Container container"
    wslc container stop $Container
    if ($LASTEXITCODE -ne 0) { throw "wslc container stop failed" }
    wslc container remove $Container
    if ($LASTEXITCODE -ne 0) { throw "wslc container remove failed" }
}

Write-Host "Starting $Container"
Write-Host "Yamcs sends CFDP to ${hostIp}:40101"
Write-Host "fdsd sends CFDP to UDP 40103, which transfer.ps1 forwards to 40102"
Invoke-Wslc run --detach --name $Container `
    --publish "${UiPort}:8090" `
    --publish "0.0.0.0:40102:40102/udp" `
    --volume "${Generated}:/opt/yamcs/etc/yamcs.cfdp.yaml" `
    --volume "opendelivery-yamcs-data:/storage/yamcs-data" `
    $Image

Write-Host "Yamcs is starting. UI: http://localhost:$UiPort"
Write-Host "Instance cfdp, service cfdp0, local entity 2, remote entity 1."
Write-Host "Next, from this directory: .\transfer.ps1"
