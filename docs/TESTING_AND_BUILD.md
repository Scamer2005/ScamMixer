# ScamMixer — Build-, Treiber- & Testanleitung (Phase 6 & 7)

## 1. Automatischer Build via GitHub Actions (Empfohlen)

Der Workflow `.github/workflows/build-windows.yml` kompiliert auf `windows-latest`:
1. Die C++20 Audio-Engine (`ScamMixer.Engine.dll`) via CMake + MSVC x64
2. Die automatisierte C++20 Testsuite (`scammixer_tests.exe`)
3. Die native .NET 8 WPF-Oberfläche (`ScamMixer.exe`) als Self-Contained `win-x64` Paket
4. Lädt das SignPath-signierte MIT-Treiberpaket von `VirtualDrivers/Virtual-Audio-Driver` herunter
5. Erstellt den fertigen Windows-Installer `dist-installer/ScamMixer-Setup-1.0.0-win-x64.msi` mit WiX Toolset v5

Lade das Artefakt **ScamMixer-Setup-win-x64-msi** aus dem GitHub-Actions-Run herunter und führe die `.msi` auf deinem Windows-10/11-PC aus.

## 2. Lokaler Windows-Build (Manuell)

Voraussetzungen auf Windows 10/11 x64:
- Visual Studio 2022/2026 (Desktop development with C++ + CMake)
- .NET 8 SDK (lädt `WixToolset.Sdk` + `WixToolset.UI.wixext` automatisch per NuGet)

```powershell
cmake -B build-engine -A x64 -DSCAMMIXER_BUILD_TESTS=ON
cmake --build build-engine --config Release --parallel
ctest --test-dir build-engine -C Release --output-on-failure

dotnet publish gui/ScamMixer.App/ScamMixer.App.csproj -c Release -r win-x64 --self-contained true -o dist-package/app
Copy-Item (Get-ChildItem build-engine -Filter "ScamMixer.Engine.dll" -Recurse | Select-Object -First 1).FullName dist-package/app/ -Force
./driver/scripts/Fetch-SignedOpenSourceDriver.ps1 -OutputDir dist-package/driver
dotnet build installer/ScamMixer.Installer.wixproj -c Release -o dist-installer
```

## 3. Phase-7-Abnahmetests auf echter Windows-Hardware

| Testfall | Prüfschritte | Erwartetes Ergebnis |
|---|---|---|
| **4 Eingänge simultan** | HW In 1–3 (Mikrofone/Line-In) + Spotify auf `ScamMixer Input` aktivieren | Alle 4 Peak-Meter bewegen sich unabhängig, sauberer Summen-Mix ohne Clipping |
| **2 Ausgänge unabhängig** | Kopfhörer auf Hardware Out, OBS/Discord auf `ScamMixer Out`; HW Out deaktivieren | `ScamMixer Out` liefert weiterhin ununterbrochenen Mix |
| **Solo & Mute** | `S` auf Kanal 4 aktivieren, `M` auf Kanal 1 | Nur Kanal 4 bleibt hörbar; beim Deaktivieren von `S` kehren alle ungemuteten Kanäle weich (5-ms-Rampe) zurück |
| **Hot-Plug im Betrieb** | USB-Mikrofon oder Kopfhörer abziehen und nach 5 s wieder einstecken | Status springt auf `Getrennt`, kein Audio-Crash/Knacken, automatische Reaktivierung nach Wiederanschluss |
| **Sample Rates & Buffer** | Wechsel zwischen 44.1 / 48 / 96 kHz sowie `Ultra Low` bis `Stable` | Tatsächliche Buffergröße (Samples) und gemessene Latenz (ms) aktualisieren sich korrekt |
| **Langzeit- & CPU-Test** | 60+ Minuten Dauerbetrieb mit allen 4 Eingängen | `XRuns: 0`, konstante geringe CPU-Last (< 2 %), kein Auseinanderdriften der Clocks |
| **Install & Uninstall** | `ScamMixer-Setup-1.0.0-win-x64.msi` installieren, danach über Windows Apps deinstallieren | UAC-Abfrage erscheint, Startmenü-Eintrag + Treiber werden installiert; Deinstallation entfernt Treiber und behält `%APPDATA%\ScamMixer\config.json` |
