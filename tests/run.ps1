# Builds and runs every regression test. -Asan uses AddressSanitizer, in its own build folder.
param([switch]$Asan, [string]$Only = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) { $cmake = "$env:ProgramFiles\CMake\bin\cmake.exe" }
$dir = if ($Asan) { "$root\build\asan" } else { "$root\build\tests" }
$flags = @('-DSOM_BUILD_TESTS=ON'); if ($Asan) { $flags += '-DSOM_TEST_ASAN=ON' }
# After the first time, the build itself notices when a CMakeLists.txt has changed.
if (-not (Test-Path "$dir\CMakeCache.txt")) {
  & $cmake -S $root -B $dir -G 'Visual Studio 17 2022' -A x64 @flags | Out-Null
  if ($LASTEXITCODE) { throw 'CMake configure failed' }
}
# The build's own exit code decides, not what is left over from an earlier one.
$log = & $cmake --build $dir --config Release --parallel 12
if ($LASTEXITCODE) { $log | Select-String 'error|warning' | Select-Object -Unique -First 40; throw 'Build failed' }
$log | Select-String 'warning C' | Select-Object -Unique -First 20
$run = @('--test-dir', $dir, '-C', 'Release', '--output-on-failure', '-j', '12')
if ($Only) { $run += @('-R', "^($Only)$") }
& "$(Split-Path $cmake)\ctest.exe" @run
exit $LASTEXITCODE
