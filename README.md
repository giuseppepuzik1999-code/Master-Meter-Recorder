# Master Meter Recorder

VST3-Plugin (zusätzlich AU auf macOS und Standalone) für den Master-Bus. Es hört
ständig mit, zeigt die Wellenform des Signals in einem kleinen Fenster und hält
die letzten 5 Minuten bereit. Per Klick holst du die letzten **1, 2 oder 5
Minuten**, lässt sie auf Wunsch **resamplen** und ziehst die fertige **.wav**
direkt in deine DAW.

![Screenshot](docs/screenshot.png)

## Bedienung

| Element | Funktion |
| --- | --- |
| Wellenform | Live-Ansicht des Master-Signals. Klick (Rechtsklick zurück) oder Mausrad wechselt den Zeitraum: 10 s, 30 s, 1, 2, 5 min. Rot = Clipping. |
| `10 s` oben rechts | Gleiches wie Klick auf die Welle: Zeitraum der Anzeige. |
| Pegelanzeige rechts | Peak L/R mit Hold (−60 bis 0 dBFS). |
| `1 min` / `2 min` / `5 min` | Holt die letzten 1/2/5 Minuten aus dem Puffer und exportiert sie. Wurde noch nicht so lange aufgenommen, wird das genommen, was da ist. |
| Samplerate | `Original` (Projekt-Samplerate) oder 44.1 / 48 / 88.2 / 96 kHz. |
| Bit-Tiefe | 16 bit (mit TPDF-Dither), 24 bit oder 32 bit float. |
| Feld „In DAW ziehen“ | Zeigt nach dem Export die Wellenform des Clips. Einfach mit der Maus in die DAW ziehen. Doppelklick zeigt die Datei im Ordner. |
| `Ordner` | Öffnet den Export-Ordner. |

Die Dateien landen in `Musik/Master Meter Recorder` (macOS: `~/Music/Master Meter Recorder`,
Windows: `C:\Users\<Name>\Music\Master Meter Recorder`) und heißen z. B.
`MMR_2026-11-30_14-03-12_2min_44k1_24bit.wav`. Sie werden nicht automatisch
gelöscht, weil manche DAWs die Datei nur verlinken statt sie zu kopieren.

## Latenz und Echtzeit-Sicherheit

- **Null Latenz:** Das Audio wird unverändert durchgereicht (keine Kopie, kein
  Delay, `setLatencySamples(0)`). Das Plugin meldet dem Host keine Latenz.
- **Audio-Thread ohne Locks und Allokationen:** Pro Block werden nur die Samples
  in einen vorab angelegten Ringpuffer kopiert (höchstens zwei `memcpy` pro
  Kanal) und ein paar Min/Max-Werte für die Anzeige berechnet. Der Puffer wird
  nur in `prepareToPlay` angelegt und bleibt erhalten, solange sich Samplerate
  und Kanalzahl nicht ändern.
- **Export im Hintergrund:** Kopieren, Resamplen (pro Kanal ein eigener Thread)
  und Schreiben laufen auf eigenen Threads. Das Audio wird dabei nie blockiert,
  und der Export läuft weiter, auch wenn das Plugin-Fenster geschlossen wird.
- **Resampling:** Kaiser-gefensterter Sinc (32 Nulldurchgänge, ca. 90 dB
  Sperrdämpfung) mit Anti-Aliasing beim Heruntertakten. 5 Minuten Stereo von
  48 kHz auf 44.1 kHz dauern etwa 3 Sekunden.
- **Speicher:** Der Puffer hält 5 min + 15 s Reserve als 32-bit float:
  ca. 120 MB bei 48 kHz Stereo, ca. 240 MB bei 96 kHz.

## Fertige Builds

Jeder Push (auf jeden Branch) baut das Plugin per GitHub Actions für Windows,
macOS (Universal) und Linux und lässt danach alle Tests laufen. Die Builds liegen
im Tab **Actions** beim jeweiligen Lauf unter **Artifacts** und bleiben 30 Tage
zum Download:

| Artifact | Inhalt |
| --- | --- |
| `MasterMeterRecorder-Windows-VST3` / `-macOS-VST3` / `-Linux-VST3` | VST3-Plugin |
| `MasterMeterRecorder-macOS-AU` | Audio Unit (`.component`) |
| `MasterMeterRecorder-<System>-Standalone` | Eigenständige App zum Ausprobieren ohne DAW |

Ein Pull Request zeigt den Status direkt an. Schlägt ein Build oder Test fehl,
wird der Lauf rot. Über **Actions → Build → Run workflow** lässt sich ein Lauf
auch von Hand starten.

Installation:

- **Windows:** `Master Meter Recorder.vst3` nach `C:\Program Files\Common Files\VST3` kopieren.
- **macOS:** `Master Meter Recorder.vst3` nach `~/Library/Audio/Plug-Ins/VST3` kopieren
  (AU: `.component` nach `~/Library/Audio/Plug-Ins/Components`). Da der Build nicht
  signiert ist, einmal im Terminal ausführen:
  `xattr -cr ~/Library/Audio/Plug-Ins/VST3/"Master Meter Recorder.vst3"`

## Selbst bauen

Voraussetzungen: CMake ≥ 3.22 und ein C++17-Compiler (Visual Studio 2022, Xcode
oder GCC/Clang). JUCE 8 wird beim Konfigurieren automatisch geladen.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Das Plugin liegt danach unter `build/MasterMeterRecorder_artefacts/Release/VST3/`.
Mit `-DJUCE_DIR=/pfad/zu/JUCE` kann eine lokale JUCE-Kopie verwendet werden.

Tests: `ctest --test-dir build -C Release` (der End-to-End-Test braucht unter
Linux ein Display, z. B. `xvfb-run`).

## Aufbau

| Datei | Inhalt |
| --- | --- |
| `Source/core/CaptureBuffer.h` | Lock-free Ringpuffer (ein Schreiber, beliebige Leser) |
| `Source/core/PeakHistory.h` | Lock-free Min/Max/RMS-Verlauf für die Anzeige (5-ms-Raster) |
| `Source/core/Resampler.h` | Offline-Resampler (Windowed Sinc) und TPDF-Dither |
| `Source/ClipExporter.*` | Hintergrund-Export: Puffer kopieren, resamplen, WAV schreiben |
| `Source/PluginProcessor.*` | Durchreichen, Aufnehmen, Zustand speichern |
| `Source/PluginEditor.*` | Oberfläche: Wellenform, Pegel, Buttons, Drag-Feld |
| `tests/` | Tests für Puffer, Resampler und einen kompletten Export |
