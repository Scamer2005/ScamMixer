# ScamMixer Virtual Audio Driver Module

ScamMixer stellt für Windows echte bidirektionale virtuelle Audiogeräte bereit:
- **Lautsprecher (ScamMixer)** (Wiedergabe-Endpunkt für Spotify, Browser, Spiele, Discord -> Kanal 4 *ScamMixer Input*)
- **Mikrofon (ScamMixer)** (Aufnahme-Endpunkt für Discord, OBS, TeamSpeak <- Ausgang *B1: ScamMixer Out*)

## Architektur & Treibersignierung (Windows 10 & 11 x64, Secure Boot kompatibel)

Windows mit aktiviertem Secure Boot erlaubt ausschließlich Kernel-Treiber (`.sys`), die gültig signiert sind.
ScamMixer verwendet deshalb keinen unsignierten oder Test-Signing-Kernel-Audio-Treiber, sondern:

1. **Microsoft-WHQL-signierter Open-Source-Hostcontroller (`usbip-win2`, BSD-2-Clause):**
   - `usbip2_ude.sys` + `usbip2_filter.sys` tragen eine offizielle **Microsoft Windows Hardware Compatibility Publisher (WHQL)**-Signatur und unterstützen Windows 10 (ab Build 17763 / 18362) sowie Windows 11 mit aktiviertem Secure Boot ohne Test-Signing-Modus.
   - `scripts/Fetch-SignedOpenSourceDriver.ps1` lädt die signierten Treiberdateien, prüft alle SHA-256-Prüfsummen und validiert die Katalogsignaturen.
   - `scripts/Install-Driver.ps1` registriert die Treiber per 64-Bit-`pnputil.exe` und legt den virtuellen USB-Hostcontroller-Knoten `ROOT\USBIP_WIN2\UDE` über `devnode.exe` (mit SetupAPI-Fallback) an.

2. **Standardmäßiger Windows-UAC1-Audiotreiber (`usbaudio.sys`):**
   - `ScamMixer.Engine.dll` (`VirtualAudioBridgeWin.cpp`, `Uac1Device.cpp`, `UsbipProtocol.cpp`) betreibt ein lokales USB-Audio-Class-1.0-Verbundgerät (`127.0.0.1`) und hängt es beim Start automatisch ohne Admin-Abfrage an den virtuellen Hostcontroller an.
   - Windows lädt automatisch seinen signierten Standardtreiber `usbaudio.sys` und stellt **Lautsprecher (ScamMixer)** sowie **Mikrofon (ScamMixer)** mit 48 kHz / 16-Bit Stereo für alle Windows-Anwendungen bereit.
