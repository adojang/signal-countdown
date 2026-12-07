# Signal Countdown

![Signal Countdown](preview.png)

A minimal dot-matrix countdown that sits on your Windows desktop wallpaper (behind the icons), with a tray icon and a small settings window.

**Windows 10 / 11 (64-bit) only.** One file, no installer, nothing else to download.

## Use

1. Download `SignalCountdown.exe` from the [latest release](../../releases/latest) and run it.
2. First run copies itself to `%LOCALAPPDATA%\SignalCountdown`, starts from there, and opens the settings window.
3. Pick the title, target date/time and the date the progress bar starts from. Save.

The app lives in the tray (notification area):

- click the icon or choose **Settings…** to change the date
- **Start with Windows** toggles autostart (on by default)
- **Open data folder** shows `config.ini`
- **Uninstall…** stops the app, removes the startup entry and deletes `%LOCALAPPDATA%\SignalCountdown`; Windows restores your normal wallpaper
- **Exit** closes it until next login

Running the downloaded exe again just updates the installed copy. The downloaded file itself is never touched, so delete it yourself after uninstalling if you like.

## If it won't start

The app shows a message explaining what's wrong, e.g. unsupported Windows version, AppData not writable (security software), Explorer not running, or the desktop refusing the attachment.

## Build

Needs Visual Studio / Build Tools with the C++ workload and a Windows SDK:

```
native\build.bat
```

This produces `native/SignalCountdown.exe` (not committed; it is published on the Releases page). Static CRT (`/MT`), so there is no Visual C++ redistributable requirement. `native/make_icon.py` regenerates `app.ico` (needs Pillow).

`signal-countdown/` is the earlier Lively Wallpaper (HTML) version, kept for reference.
