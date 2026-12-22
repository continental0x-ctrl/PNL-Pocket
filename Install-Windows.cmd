@echo off
setlocal
pushd "%~dp0firmware" || exit /b 1
powershell.exe -NoProfile -Command "$pio = Join-Path $env:USERPROFILE '.platformio\penv\Scripts\platformio.exe'; if (-not (Test-Path -LiteralPath $pio)) { $pio = (Get-Command platformio.exe -ErrorAction Stop).Source }; & $pio device list; $port = (Read-Host 'USB port (Enter = COM3)').Trim(); if (-not $port) { $port = 'COM3' }; if ($port -notmatch '^COM[0-9]+$') { Write-Host 'Invalid COM port'; exit 1 }; & $pio run -e ttgo-t-display --target upload --upload-port $port; exit $LASTEXITCODE"
set "result=%ERRORLEVEL%"
popd
pause
exit /b %result%
