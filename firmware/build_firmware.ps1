# Build the 4 firmware images from the command line (Simplicity Studio must be installed, not opened).
# Needs Simplicity Studio 5, Simplicity SDK 2024.6.2, GNU ARM 12.2.
#   powershell -ExecutionPolicy Bypass -File firmware\build_firmware.ps1 [-Only basic|node|prov|sensor]
# Sources + build_support\ are merged into $Work (path without spaces), images go to firmware\out\.
param(
  [ValidateSet('all','basic','node','prov','sensor')][string]$Only = 'all',
  [string]$Studio = 'C:\SiliconLabs\SimplicityStudio\v5_3',
  [string]$Sdk    = '',
  [string]$Work   = 'C:\gtmt_build',
  [string]$Out    = (Join-Path $PSScriptRoot 'out')
)
if (-not $Sdk) {
  # Can dung ban 2024.6.2: nhan dien bang file mo ta SDK
  $Sdk = Get-ChildItem "$env:USERPROFILE\SimplicityStudio\SDKs" -Directory -ErrorAction SilentlyContinue |
    Where-Object { (Test-Path "$($_.FullName)\simplicity_sdk.slcs") -and
                   (Select-String -Path "$($_.FullName)\simplicity_sdk.slcs" -Pattern '2024\.6\.2' -Quiet) } |
    Select-Object -First 1 -ExpandProperty FullName
}
if (-not $Sdk) { Write-Host '[LOI] Khong thay Simplicity SDK 2024.6.2. Truyen -Sdk "duong dan SDK".' -ForegroundColor Red; exit 1 }
$gcc = Join-Path $Studio 'developer\toolchains\gnu_arm\12.2.rel1_2023.7'
$mk  = Join-Path $Studio 'support\common\build\msys\1.0\bin'
foreach ($p in $gcc, $mk) { if (-not (Test-Path $p)) { Write-Host "[LOI] Khong thay $p" -ForegroundColor Red; exit 1 } }
$env:PATH += ";$mk"     # them vao CUOI PATH, dung them vao dau
$sdkF = $Sdk -replace '\\','/'; $gccF = ($gcc -replace '\\','/') + '/'

$list = @(
  @{k='basic';  dir='sensor_basic';     name='gtmt_cau11'},
  @{k='node';   dir='mesh_node';        name='mesh_node_2'},
  @{k='prov';   dir='mesh_provisioner'; name='mesh_provisioner_2'},
  @{k='sensor'; dir='sensor_adv';       name='sensor_adv_2'})
$secrets = Join-Path $PSScriptRoot 'common\secrets.h'
if (-not (Test-Path $secrets)) {
  Write-Host '[!] common\secrets.h not found: using the PUBLIC demo keys. Do not deploy this build.' -ForegroundColor Yellow
  $secrets = Join-Path $PSScriptRoot 'common\secrets.example.h'
}
New-Item -ItemType Directory -Force $Work, $Out | Out-Null
$bad = 0
foreach ($t in $list) {
  if ($Only -ne 'all' -and $Only -ne $t.k) { continue }
  $d = Join-Path $Work $t.dir
  New-Item -ItemType Directory -Force $d | Out-Null
  Copy-Item (Join-Path $PSScriptRoot "build_support\$($t.dir)\*") $d -Recurse -Force
  Copy-Item (Join-Path $PSScriptRoot "$($t.dir)\*.c"), (Join-Path $PSScriptRoot "$($t.dir)\*.h") $d -Force
  Copy-Item $secrets (Join-Path $d 'secrets.h') -Force
  Write-Host "== $($t.name)" -ForegroundColor Cyan
  Push-Location $d
  $log = Join-Path $d 'build.log'
  cmd /c "make -j8 -f $($t.name).Makefile all BASE_SDK_PATH=$sdkF ARM_GCC_DIR=$gccF > build.log 2>&1"
  $rc = $LASTEXITCODE
  Pop-Location
  $s37 = Join-Path $d "build\debug\$($t.name).s37"
  if ($rc -eq 0 -and (Test-Path $s37)) {
    Copy-Item $s37 $Out -Force
    Write-Host "   OK -> $Out\$($t.name).s37" -ForegroundColor Green
  } else {
    $bad++; Write-Host "   LOI, xem $log" -ForegroundColor Red
    Select-String -Path $log -Pattern 'error|undefined|\*\*\*' | Select-Object -First 8 | ForEach-Object { '   ' + $_.Line }
  }
}
exit $bad
