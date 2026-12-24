# Exercises the real installer sections with an isolated product registration and folders.
# No real som processes, shortcuts, registry entries, cache, or preferences are touched.
param([string]$Makensis = "${env:ProgramFiles(x86)}\NSIS\makensis.exe")
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$temp = Join-Path $env:TEMP "som-installer-tests-$PID"
if (-not (Test-Path -LiteralPath "$root\build\Release\som.exe")) { throw 'Build som first: ./build.ps1 -SkipInstaller' }
$registryPaths = @('Software\som-installer-test', 'Software\Microsoft\Windows\CurrentVersion\Uninstall\som-installer-test')
$views = @([Microsoft.Win32.RegistryView]::Registry32, [Microsoft.Win32.RegistryView]::Registry64)
foreach ($view in $views) {
  $hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser, $view)
  try {
    foreach ($path in $registryPaths) {
      $key = $hive.OpenSubKey($path)
      if ($key) { $key.Dispose(); throw "Test registration already exists: $path. Clean up the previous test first." }
    }
  } finally { $hive.Dispose() }
}

function Run-Setup([string]$exe, [string]$destination) {
  $process = Start-Process -FilePath $exe -ArgumentList "/S /D=$destination" -Wait -PassThru
  if ($process.ExitCode -ne 0) { throw "Installer exited with $($process.ExitCode): $exe" }
}

try {
  New-Item -ItemType Directory -Path $temp | Out-Null
  $source = Get-Content -LiteralPath "$root\installer\som.nsi" -Raw
  # The library, playlists and preferences are never the installer's business.
  if ($source -match '(?m)^[^;\r\n]*\$APPDATA') { throw 'The installer touches %APPDATA%' }
  $source = $source.Replace('Uninstall\som"', 'Uninstall\som-installer-test"')
  $source = $source.Replace('"Software\som"', '"Software\som-installer-test"')
  $source = $source.Replace('$LOCALAPPDATA\Programs\som', "$temp\default")
  $source = $source.Replace('$LOCALAPPDATA\som', "$temp\cache")
  $source = $source.Replace('$SMPROGRAMS\som.lnk', "$temp\som.lnk")
  $source = $source.Replace('taskkill /IM som.exe /F', 'cmd /c exit 0')
  $source = $source.Replace('..\resources\som.ico', "$root\resources\som.ico")
  Set-Content -LiteralPath "$temp\test.nsi" -Value $source -Encoding UTF8
  & $Makensis /V2 "/DSRCDIR=$root\build\Release" "/DOUTDIR=$temp" "/DTESTROOT=$temp" "$PSScriptRoot\legacy-installer.nsi"
  if ($LASTEXITCODE) { throw 'Legacy fixture compilation failed' }
  & $Makensis /V2 /DVERSION=0.3.0 "/DSRCDIR=$root\build\Release" "/DOUTDIR=$temp" "$temp\test.nsi"
  if ($LASTEXITCODE) { throw 'Isolated installer compilation failed' }

  # What versions with the YouTube player left beside the secrets, and what som itself keeps there.
  $kept = @('secrets\library-key', 'server-songs.json', 'cache\cover')
  foreach ($file in $kept + 'WebView2\Default\Cookies') { $null = New-Item -ItemType File -Force -Path "$temp\cache\$file" -Value 'x' }

  $legacy = "$temp\legacy install"
  $current = "$temp\current install"
  Run-Setup "$temp\legacy.exe" $legacy
  Run-Setup "$temp\som-setup-0.3.0.exe" $current
  foreach ($file in @('som.exe', 'uninstall.exe', 'web\obsolete.js', 'fonts\obsolete.ttf')) {
    if (Test-Path -LiteralPath "$legacy\$file") { throw "Old packaged file survived upgrade: $file" }
  }
  if (-not (Test-Path -LiteralPath "$legacy\legacy-only.txt")) { throw 'Upgrade deleted an unrelated user file' }
  foreach ($file in @('som.exe', 'uninstall.exe', 'fonts\Inter-Regular.ttf')) {
    if (-not (Test-Path -LiteralPath "$current\$file")) { throw "New package is missing: $file" }
  }
  if ((Get-FileHash "$current\som.exe").Hash -ne (Get-FileHash "$root\build\Release\som.exe").Hash) {
    throw 'Installer did not package the latest executable'
  }
  if (Test-Path -LiteralPath "$current\web") { throw 'The retired player page was installed' }

  # A second run exercises replacing the new 64-bit registration in the same destination.
  Run-Setup "$temp\som-setup-0.3.0.exe" $current
  $hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser, [Microsoft.Win32.RegistryView]::Registry64)
  try {
    $key = $hive.OpenSubKey($registryPaths[1])
    try {
      if (-not $key -or $key.GetValue('DisplayVersion') -ne '0.3.0' -or $key.GetValue('InstallLocation') -ne $current) {
        throw 'Upgrade registration has the wrong version or destination'
      }
    } finally { if ($key) { $key.Dispose() } }
  } finally { $hive.Dispose() }
  $process = Start-Process -FilePath "$current\uninstall.exe" -ArgumentList "/S _?=$current" -Wait -PassThru
  if ($process.ExitCode -ne 0 -or (Test-Path -LiteralPath "$current\som.exe")) { throw 'New uninstaller failed' }
  if (Test-Path -LiteralPath "$temp\cache\WebView2") { throw "The old player's folder was left behind" }
  foreach ($file in $kept) { if (-not (Test-Path -LiteralPath "$temp\cache\$file")) { throw "An upgrade removed $file" } }
  'Installer smoke tests passed: legacy custom-path upgrade, latest payload, same-path reinstall, what an upgrade keeps, and uninstall.'
} finally {
  foreach ($view in $views) {
    $hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser, $view)
    try { foreach ($path in $registryPaths) { $hive.DeleteSubKeyTree($path, $false) } }
    finally { $hive.Dispose() }
  }
  if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Recurse -Force }
}
