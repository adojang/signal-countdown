# Installs Signal Countdown wallpaper: copies exe to %LOCALAPPDATA%, starts at logon (HKCU Run), launches now.
$dst = Join-Path $env:LOCALAPPDATA 'SignalCountdown'
New-Item -ItemType Directory -Force $dst | Out-Null
Stop-Process -Name SignalCountdown -Force -ErrorAction SilentlyContinue; Start-Sleep 1
Copy-Item (Join-Path $PSScriptRoot 'SignalCountdown.exe') $dst -Force
$exe = Join-Path $dst 'SignalCountdown.exe'
Set-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -Name SignalCountdown -Value "`"$exe`""
Start-Process $exe
"Installed to $exe and set to start at logon."
