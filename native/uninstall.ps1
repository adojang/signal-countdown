Stop-Process -Name SignalCountdown -Force -ErrorAction SilentlyContinue
Remove-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -Name SignalCountdown -ErrorAction SilentlyContinue
Remove-Item (Join-Path $env:LOCALAPPDATA 'SignalCountdown') -Recurse -Force -ErrorAction SilentlyContinue
"Removed. (Explorer restores your normal wallpaper.)"
