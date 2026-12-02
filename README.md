# ScamMixer

Nativer, latenzoptimierter Windows-Desktop-Audio-Mixer in C++20 (WASAPI Shared/Exclusive + dynamisches ASIO) und C# (.NET 8 WPF).

## Funktionsumfang

- **Bis zu 4 Eingangskanäle:**
  - 3 konfigurierbare physische Hardware-Eingänge (Mikrofon, Line-In, Audio-Interface) mit automatischer Geräteerkennung
  - 1 virtueller Windows-Wiedergabeeingang **ScamMixer Input** (für Spotify, Browser, Spiele, Discord)
  - Pro Kanal: Ein/Aus-Schalter, Geräteauswahl, vertikaler dB-Fader (`-60 dB` bis `+12 dB`), dB-Anzeige, Stereo-Peak-Meter, Mute (`M`) und Solo (`S`)
- **2 unabhängige Ausgänge:**
  - Konfigurierbarer physischer Hardware-Ausgang (Kopfhörer, Lautsprecher, Interface)
  - Virtueller Windows-Aufnahmeausgang **ScamMixer Out** (für Discord, OBS, TeamSpeak)
- **Echtzeit-Audio-Engine:**
  - Zero-Allocation Echtzeit-Mix-Loop mit lock-freien SPSC-Ringbuffern
  - MMCSS `"Pro Audio"` Thread-Priorität
  - Adaptive Cubic-Hermite-Resampler + PI-Clock-Drift-Kompensation bei asynchronen Hardware-Clocks
  - Latenz-Presets (`Ultra Low`, `Low`, `Balanced`, `Stable`) mit Anzeige der tatsächlich ausgehandelten Buffergröße und Latenz
- **Systemintegration & Installer:**
  - Persistente Einstellungen unter `%APPDATA%\ScamMixer\config.json`
  - Hot-Plug-Erkennung und automatische Wiederherstellung über `IMMNotificationClient`
  - Windows-Autostart, Minimieren in den System-Tray, WiX-v5-MSI-Installer

## Build & Installation

Siehe [docs/TESTING_AND_BUILD.md](docs/TESTING_AND_BUILD.md) für den lokalen Windows-Build, die GitHub-Actions-Pipeline zur automatischen Erstellung von `ScamMixer-Setup-1.0.0-win-x64.msi` sowie die vollständige Phase-7-Testmatrix.
