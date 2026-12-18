# Drive Class 1, Class 2, directory listing, and remote put against the Yamcs lab.
# start.ps1 must already be running. fdsd is started in Fedora WSL.
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

$Api = "http://127.0.0.1:8092"
$Bin = if ($args[0]) { $args[0] } else { "/tmp/fds-build" }
$RunDir = Join-Path $PSScriptRoot "run"
$Lab = Join-Path $RunDir "lab"

function Get-WslGateway {
    $line = wsl -d Fedora -e bash -lc "ip route show default | awk '{print `$3; exit}'"
    if ($LASTEXITCODE -ne 0 -or -not $line) {
        throw "Could not read the default gateway inside Fedora WSL."
    }
    return ($line | Select-Object -First 1).Trim()
}

function Wait-Yamcs {
    $deadline = (Get-Date).AddMinutes(2)
    while ((Get-Date) -lt $deadline) {
        try {
            $payload = Invoke-RestMethod -Uri "$Api/api/instances" -TimeoutSec 3
            foreach ($item in @($payload.instances)) {
                if ($item.name -eq "cfdp" -and $item.state -eq "RUNNING") {
                    return
                }
            }
        } catch {
        }
        Start-Sleep -Seconds 2
    }
    throw "Yamcs did not reach the cfdp instance. Is .\start.ps1 still starting?"
}

function Wait-Transfer {
    param([string]$Id)
    $deadline = (Get-Date).AddMinutes(2)
    while ((Get-Date) -lt $deadline) {
        $transfer = Invoke-RestMethod -Uri "$Api/api/filetransfer/cfdp/cfdp0/transfers/$Id"
        $state = $transfer.state
        if ($state -eq "COMPLETED") { return $transfer }
        if ($state -eq "FAILED" -or $state -eq "CANCELLED" -or $state -eq "SUSPENDED") {
            throw "transfer $Id ended $state"
        }
        Start-Sleep -Seconds 1
    }
    throw "transfer $Id did not finish"
}

function Send-Upload {
    param([string]$Name, [bool]$Reliable)
    $path = Join-Path $RunDir $Name
    [System.IO.File]::WriteAllBytes($path, [Text.Encoding]::ASCII.GetBytes("yamcs-$Name"))
    Invoke-RestMethod -Method Post -Uri "$Api/api/storage/buckets/cfdpUp/objects/$Name" `
        -InFile $path -ContentType "application/octet-stream" | Out-Null
    $body = @{
        direction = "UPLOAD"
        bucket = "cfdpUp"
        objectName = $Name
        remotePath = $Name
        source = "id2"
        destination = "id1"
        options = @{ reliable = $Reliable }
    } | ConvertTo-Json
    $created = Invoke-RestMethod -Method Post -Uri "$Api/api/filetransfer/cfdp/cfdp0/transfers" `
        -ContentType "application/json" -Body $body
    $done = Wait-Transfer -Id $created.id
    $got = (wsl -d Fedora -e bash -lc "cat /tmp/opendelivery-yamcs/store/$Name").Trim()
    if ($LASTEXITCODE -ne 0 -or $got -ne "yamcs-$Name") {
        throw "$Name was not stored as yamcs-$Name"
    }
    Write-Host "upload $Name reliable=$Reliable $($done.state)"
}

Wait-Yamcs

Stop-Job -Name yamcs-udp-relay -ErrorAction SilentlyContinue
Remove-Job -Name yamcs-udp-relay -Force -ErrorAction SilentlyContinue
$relay = Start-Job -Name yamcs-udp-relay -ScriptBlock {
    $listen = New-Object System.Net.Sockets.UdpClient 40103
    $send = New-Object System.Net.Sockets.UdpClient
    $target = New-Object System.Net.IPEndPoint ([Net.IPAddress]::Loopback, 40102)
    while ($true) {
        $remote = New-Object System.Net.IPEndPoint ([Net.IPAddress]::Any, 0)
        $bytes = $listen.Receive([ref]$remote)
        [void]$send.Send($bytes, $bytes.Length, $target)
    }
}
$deadline = (Get-Date).AddSeconds(5)
while ((Get-Date) -lt $deadline -and -not (Get-NetUDPEndpoint -LocalPort 40103 -ErrorAction SilentlyContinue)) {
    Start-Sleep -Milliseconds 100
}
if (-not (Get-NetUDPEndpoint -LocalPort 40103 -ErrorAction SilentlyContinue)) {
    throw "UDP relay did not bind port 40103"
}

$peer = Get-WslGateway
$script = (wsl -d Fedora -e wslpath -a (Join-Path $PSScriptRoot "run-fdsd.sh")).Trim()
$proc = Start-Process -FilePath "wsl.exe" -PassThru -WindowStyle Hidden -ArgumentList @(
    "-d", "Fedora", "-e", "bash", $script, $Bin, $peer
)
try {
    $deadline = (Get-Date).AddSeconds(20)
    $listening = $false
    while ((Get-Date) -lt $deadline) {
        wsl -d Fedora -e test -S /tmp/opendelivery-fdsd.varlink
        if ($LASTEXITCODE -eq 0) {
            $listening = $true
            break
        }
        Start-Sleep -Milliseconds 200
    }
    if (-not $listening) {
        throw "fdsd did not listen. Build it in Fedora at $Bin or pass that directory."
    }

    Send-Upload -Name "class1.bin" -Reliable $false
    Send-Upload -Name "class2.bin" -Reliable $true

    $listBody = @{
        source = "id2"
        destination = "id1"
        remotePath = "/"
    } | ConvertTo-Json
    Invoke-RestMethod -Method Post -Uri "$Api/api/filetransfer/cfdp/cfdp0/files:sync" `
        -ContentType "application/json" -Body $listBody | Out-Null
    $listed = $false
    $deadline = (Get-Date).AddSeconds(40)
    while ((Get-Date) -lt $deadline) {
        $files = Invoke-RestMethod -Uri "$Api/api/filetransfer/cfdp/cfdp0/files?source=id2&destination=id1&remotePath=/"
        $names = @($files.files | ForEach-Object { $_.name })
        if ($names -contains "payload.bin") {
            $listed = $true
            break
        }
        Start-Sleep -Seconds 1
    }
    if (-not $listed) {
        throw "directory listing did not include payload.bin"
    }
    Write-Host "directory listing saw payload.bin"

    $download = @{
        direction = "DOWNLOAD"
        bucket = "cfdpDown"
        objectName = "from-obc.bin"
        remotePath = "payload.bin"
        source = "id1"
        destination = "id2"
        options = @{ reliable = $false }
    } | ConvertTo-Json
    $created = Invoke-RestMethod -Method Post -Uri "$Api/api/filetransfer/cfdp/cfdp0/transfers" `
        -ContentType "application/json" -Body $download
    Wait-Transfer -Id $created.id | Out-Null
    $fetched = Join-Path $RunDir "from-obc.bin"
    Invoke-WebRequest -Uri "$Api/api/storage/buckets/cfdpDown/objects/from-obc.bin" -OutFile $fetched
    $text = [System.IO.File]::ReadAllText($fetched).Trim()
    if ($text -ne "payload-from-obc") {
        throw "remote put returned '$text'"
    }
    Write-Host "remote put delivered payload.bin"
    Write-Host "yamcs udp transfers passed"
} finally {
    Stop-Job -Name yamcs-udp-relay -ErrorAction SilentlyContinue
    Remove-Job -Name yamcs-udp-relay -Force -ErrorAction SilentlyContinue
    $pidFile = Join-Path $RunDir "fdsd.pid"
    if (Test-Path $pidFile) {
        $linuxPid = (wsl -d Fedora -e wslpath -a $pidFile).Trim()
        wsl -d Fedora -e bash -lc "if [ -f '$linuxPid' ]; then kill -KILL `$(cat '$linuxPid') || true; fi"
    }
    if ($proc -and -not $proc.HasExited) {
        Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
    }
}
