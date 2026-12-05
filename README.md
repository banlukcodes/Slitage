# Slitage

**Rör, band och ljudkodek i ett plugin** för macOS (AU, VST3, AAX och fristående app). Slitage kombinerar ett rörsteg
(en triod, 12AX7, 12AT7 eller 12AU7, eller ett push-pull-slutsteg med 6L6GC eller EL34), en bandspelare (kassett eller
rullband) och en perceptuell ljudkodek, i den ordning man väljer. En emfas runt röret och bandet styr vilka frekvenser
som mättas först, och 0 VU kan kalibreras mellan −24 och −8 dBFS. Röret har en VU-mätare, bandet ett oskilloskop och
kodeken en goniometer, och exakta värden kan skrivas in under vreden. Förinställningarna är ordnade efter användning (trummor, bas, sång,
klaviatur och gitarr, mixbuss och master, lo-fi, nätverk), och läget LOW LATENCY tar ner fördröjningen från 55 ms till
4 ms (vid 48 kHz) för inspelning och medhörning.

- Manual för användare (svenska): [Docs/Slitage-manual.html](Docs/Slitage-manual.html). Den öppnas också från pluginet via menyn ⋯ → User manual (svenska).
- Färdiga filer att dela: `Release/` (skapas av `scripts/make-release.sh`).

## Mappar

| Mapp | Innehåll |
|---|---|
| `Source/dsp/` | Ljudmotorn: `Engine` (kedjan i sex ordningar, nivåer, mix, bypass och konstant latens), `AnalogSections` (röret och bandet som sektioner, var och en med egen översampling), `Metering` (VU-nålen enligt IEC 60268-17 och mätpunkterna för VU-mätaren, oskilloskopet och goniometern), `TubeModel` (triodsteget), `PowerTube` (push-pull-slutsteget med egen översampling), `Emphasis` (för- och avbetoningen runt röret och bandet), `TapeModel` (bandspelaren), `Codec` (MDCT-kodeken med psykoakustisk modell, paketförlust och jitter), `Filters`, `Common` |
| `Source/` | Plugin-processor, parametrar, förinställningar, ångra/gör om och editorn |
| `Source/gui/` | Utseende (`LookAndFeel`, och `Silver`: anlupet silver och skrynklig folie, ritat med brus från fasta frön), rattar och knappar (`Controls`), mätarna (`Views`: VU-mätare för röret, oskilloskop för bandet, goniometer för kodeken, den klickbara signalkedjan och nivåmätarna) och Lindras kattsiluett (`CatLogo`) |
| `Tests/` | `DspTests` (mätningar och WAV-exempel), `PluginTests` (processor och skärmbilder), `HostTests` (laddar AU och VST3 som en DAW) |
| `Docs/` | Manualen (byggs in i pluginet) |
| `Installer/` | Installationsskript och LÄS MIG för zip-filen |
| `scripts/` | `make-release.sh`: bygger, testar och packar |
| `JUCE/` | Ramverket JUCE 9 (git-submodul från github.com/juce-framework/JUCE) |

## Bygga

Kräver Xcode och CMake (`brew install cmake`). JUCE 9.0.6 ligger som git-submodul i `JUCE/`. På en ny klon hämtar du den med `git submodule update --init --depth 1`.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
cmake --build build --target Slitage_AU Slitage_VST3 Slitage_AAX Slitage_Standalone -j 16
```

AU och VST3 installeras automatiskt i `~/Library/Audio/Plug-Ins`. AAX hamnar osignerad i `Release/AAX (unsigned)`.

Allt i ett steg, med tester och zip-fil:

```bash
./scripts/make-release.sh
```

## Testa

```bash
./build/SlitageDspTests_artefacts/Release/SlitageDspTests build/test-output        # DSP-mätningar och WAV-exempel
./build/SlitagePluginTests_artefacts/Release/SlitagePluginTests build/test-output  # processor och skärmbilder
./build/SlitageHostTests_artefacts/Release/SlitageHostTests                        # laddar AU och VST3
auval -strict -v aufx Sltg Lnda                                                    # Apples AU-validering
```

DSP-testerna kontrollerar bland annat följande:
- Perfekt rekonstruktion i MDCT-transformen (Princen & Bradley 1986) vid alla blocklängder och samplingsfrekvenser.
- Bitexakt fördröjning när allt är avstängt, och att varje sektion ligger exakt på den rapporterade latensen.
- Att kodeken håller bithastigheten, att lågpasset följer LAME:s tabell, att pre-echo växer med blocklängden och att
  avkodat + borttaget blir originalet.
- Joint stereo, paketförlust (Gilbert–Elliott) och jitter.
- Rörets övertoner per rörtyp och drive, nivåkompensationen och att vikningen ligger under −70 dB.
- Slutrören mot databladens driftpunkter (GE 6L6-GC, Ei-RC EL34): viloström, uteffekt, distorsion och strömmar; bias,
  övertoner, kompression förbi full effekt, halvbandsfiltren och att anodspänningen löses exakt.
- Kalibreringen (−24 till −8 dBFS) och emfasen: att avbetoningen tar ut förbetoningen exakt, också medan vreden rör sig.
- Bandets frekvensgång mot konstruktionskurvan (IEC/NAB/AES), MOL, bias, brus och svaj.
- Låg latens: bitexakt fördröjning vid alla samplingsfrekvenser, tidsjustering i alla sex ordningar, klickfria byten
  av läget och att wow aldrig når utanför den korta fördröjningen.
- Klickfria byten av ordningen, VU-mätarens ballistik och kalibrering, att oskilloskopets och goniometerns bilder ligger rätt i tid, och hur kodeken ändrar stereobredden.
- Slumpmässiga blockstorlekar, extrema nivåer, NaN i indata och CPU-belastning.

Plugintesterna kör pluginet som en DAW gör: parametrar, latens och latensläge, bypass och mix, nivåmatchning (också
för varje förinställning), alla samplingsfrekvenser, sparade inställningar, kalibreringen, förinställningar, A/B, ångra (också
för omkopplare), inskrivna värden, slumpmässig automation, att plattorna följer signalkedjans sex ordningar och skärmbilder av gränssnittet i flera storlekar.

## Versioner

Versionsnumret står bara i `project()` i `CMakeLists.txt`. Pluginet och skripten läser det därifrån. Manualen och
LÄS MIG har det i klartext.

## Licens

Slitage är byggt med JUCE och licensierat under GNU Affero General Public License version 3 (se `LICENSE.md`).
