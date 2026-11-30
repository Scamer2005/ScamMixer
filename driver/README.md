# ScamMixer Virtual Audio Driver Module

ScamMixer benötigt echte virtuelle Windows-Audiogeräte:
- **ScamMixer Input** (Wiedergabe-Endpunkt für Spotify, Browser, Spiele, Discord)
- **ScamMixer Out** (Aufnahme-Endpunkt für Discord, OBS, TeamSpeak)

## Lizenz & Treibersignierung (Windows 10 / 11 x64)

Unter 64-Bit-Windows mit aktiviertem Secure Boot erlaubt Microsoft ausschließlich Kernel-Treiber (`.sys`), die entweder über Microsoft WHQL / Attestation Signing (EV-Zertifikat) oder über ein anerkanntes Open-Source-Signing-Programm (z. B. SignPath.io) signiert sind.

Dieses Modul unterstützt zwei nahtlose Wege auf MIT-Lizenzbasis:

1. **Integrierter SignPath-signierter Open-Source-Treiber (Standard für `ScamMixer-Setup.exe`):**
   - `scripts/Fetch-SignedOpenSourceDriver.ps1` lädt das offiziell signierte MIT-Release von `VirtualDrivers/Virtual-Audio-Driver` herunter.
   - `scripts/Install-Driver.ps1` registriert das Treiberpaket per `pnputil.exe /add-driver ... /install` und benennt die Endpunkte über die Windows Endpoint-Property-Registry sauber für ScamMixer.
   - Funktioniert auf Endanwender-PCs **ohne** Deaktivierung von Secure Boot oder Test-Signing-Modus.

2. **Eigenes isoliertes Dual-Endpoint WDM/WaveRT-Treibermodul (`ScamMixerVAD/`):**
   - Basiert auf dem MIT-lizenzierten Microsoft-SysVAD-Muster (PortCls + WaveRT) und trennt `ScamMixer Input` (Render + Loopback) strikt von `ScamMixer Out` (separater Render-Sink -> Capture-Ringpuffer), um jegliches Übersprechen auszuschließen.
   - Für lokale Tests ohne EV-Zertifikat liegt `scripts/New-DevTestCert.ps1` bei (erfordert Test-Signing-Modus `bcdedit /set testsigning on`).
   - Für Releases lässt sich das kompilierte `ScamMixerVAD.sys` in GitHub Actions über ein eigenes SignPath- oder EV-Code-Signing-Zertifikat signieren.
