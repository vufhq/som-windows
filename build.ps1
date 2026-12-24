# Builds som.exe and, unless -SkipInstaller, the installer and its update manifest in dist\.
# Publishing an update: upload dist\som-setup-<version>.exe and dist\latest.json to -UpdateBaseUrl.
param(
  [ValidateSet('Release', 'Debug')] [string]$Config = 'Release',
  [switch]$SkipInstaller,
  [string]$UpdateBaseUrl = 'https://som.vufh.dev/desktop',
  [string]$ReleaseNotes = ''
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

function Find-Tool($name, [string[]]$candidates) {
  $cmd = Get-Command $name -ErrorAction SilentlyContinue
  if ($cmd) { return $cmd.Source }
  foreach ($p in $candidates) { if (Test-Path $p) { return $p } }
  throw "$name not found. See README.md for the one-time toolchain setup."
}

$cmake = Find-Tool 'cmake' @("$env:ProgramFiles\CMake\bin\cmake.exe")
& $cmake -S $root -B "$root\build" -G 'Visual Studio 17 2022' -A x64
if ($LASTEXITCODE) { throw 'CMake configure failed' }
& $cmake --build "$root\build" --config $Config --parallel
if ($LASTEXITCODE) { throw 'Build failed' }
Write-Host "Built $root\build\$Config\som.exe"

if (-not $SkipInstaller) {
  $nsis = Find-Tool 'makensis' @("${env:ProgramFiles(x86)}\NSIS\makensis.exe", "$env:ProgramFiles\NSIS\makensis.exe")
  $version = (Select-String -Path "$root\CMakeLists.txt" -Pattern 'project\(som VERSION ([\d.]+)').Matches[0].Groups[1].Value
  New-Item -ItemType Directory -Force "$root\dist" | Out-Null
  & $nsis /V2 "/DVERSION=$version" "/DSRCDIR=$root\build\$Config" "/DOUTDIR=$root\dist" "$root\installer\som.nsi"
  if ($LASTEXITCODE) { throw 'Installer build failed' }
  $installer = "$root\dist\som-setup-$version.exe"
  Write-Host "Installer: $installer"

  # The manifest som checks for updates. It must be served over https, beside the installer.
  $manifest = [ordered]@{
    version = $version
    url     = "$($UpdateBaseUrl.TrimEnd('/'))/som-setup-$version.exe"
    sha256  = (Get-FileHash $installer -Algorithm SHA256).Hash.ToLowerInvariant()
    notes   = $ReleaseNotes
  }
  [IO.File]::WriteAllText("$root\dist\latest.json", ($manifest | ConvertTo-Json), (New-Object Text.UTF8Encoding $false))
  Write-Host "Update manifest: $root\dist\latest.json"
}
