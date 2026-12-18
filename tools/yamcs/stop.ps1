# Stop the OpenDelivery Yamcs container started by start.ps1.
$ErrorActionPreference = "Stop"
wslc container stop opendelivery-yamcs
wslc container remove opendelivery-yamcs
Write-Host "Stopped opendelivery-yamcs. The volume opendelivery-yamcs-data is still there."
Write-Host "Remove the archive with: wslc volume remove opendelivery-yamcs-data"
