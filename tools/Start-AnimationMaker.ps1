param([switch]$NoRestore)
$ErrorActionPreference='Stop'
$taskRoot=Split-Path $PSScriptRoot -Parent
$taskExe=Join-Path $taskRoot 'build-fast/dist/AnimationMaker/AnimationMaker.exe'
if (-not (Test-Path -LiteralPath $taskExe)) { throw 'Build Animation Maker with cmake --preset custom-fast and cmake --build --preset custom-fast first.' }
$env:TEMP=Join-Path $taskRoot 'local/tmp'
$env:TMP=$env:TEMP
$taskArgs=@('--project',('"'+$taskRoot+'"'))
if ($NoRestore) {$taskArgs+='--no-restore'}
# This is the interactive application requested by the user.
Start-Process -FilePath $taskExe -WorkingDirectory (Split-Path $taskExe) -ArgumentList $taskArgs
