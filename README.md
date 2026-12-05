# Slitage

**Kassett och ljudkodek i ett texturplugin** för macOS (AU, VST3, AAX och fristående app). Slitage får ljud att låta
inspelat på kassett, komprimerat till en ljudfil eller skickat över en dålig förbindelse, i den ordning man väljer.
Kassetten har tre bandtyper (IEC typ I, II och IV) och tre däck (studio, hem och bärbar), med magnetisk hysteres,
bias, bandbrus och svaj, ett slitet band, ett snett tonhuvud och kopior i upp till fem generationer. Kodeken är en
perceptuell transformkodek av samma slag som MP3 och AAC, med paketförlust och jitter. En emfas runt kassetten styr
vilka frekvenser som mättas först, och 0 dB på kassetten kan kalibreras mellan −24 och −8 dBFS. Referenstonen kommer
ut med samma nivå oavsett band, däck, inspelningsnivå, bias och emfas (inom 0,02 dB), så jämförelser gäller klang och
inte loudness. Exakta värden kan skrivas in under vreden, de 36 förinställningarna är ordnade efter användning
(trummor, bas, sång, klaviatur och gitarr, mixbuss och master, lo-fi, nätverk), och läget LOW LATENCY tar ner
fördröjningen från 53,9 ms till 2,8 ms (vid 48 kHz) för inspelning och medhörning.

Gränssnittet är ljust och glansigt: himmel, frostat glas och gel i sektionernas färger (kassetten orange, kodeken
blå). Kassetten visas med navar som snurrar medan ljud spelas och en inspelningsmätare, kodeken med spektrumet före
och efter kodningen. Inget blinkar eller skakar.

- Manual för användare (svenska): [Docs/Slitage-manual.html](Docs/Slitage-manual.html). Den öppnas också från pluginet via menyn ⋯ → User manual (svenska).
- Färdiga filer att dela: `Release/` (skapas av `scripts/make-release.sh`).

## Mappar

| Mapp | Innehåll |
|---|---|
| `Source/dsp/` | Ljudmotorn: `Engine` (kedjan i två ordningar, nivåer, mix, bypass, kalibrering och konstant latens, också i LOW LATENCY), `AnalogSections` (kassetten som sektion, med egen översampling, emfas och inspelningsmätare), `TapeModel` (kassetten: bandtyperna, däcken, hysteresen, bias, utjämningen, bruset, svajet, slitaget, azimuten och generationerna), `Codec` (MDCT-kodeken med psykoakustisk modell, joint stereo, paketförlust och jitter), `Emphasis` (för- och avbetoningen runt kassetten), `Metering` (mätpunkten för inspelningsnivån), `Filters`, `Common` |
| `Source/` | Plugin-processor, parametrar (och uppgraderingen av sessioner från 1.x), förinställningar, ångra/gör om och editorn |
| `Source/gui/` | Utseende (`LookAndFeel`: himmel, frostat glas och gel), rattar och knappar (`Controls`), displayerna (`Views`: kassetten med inspelningsmätaren, kodekens spektrum, den klickbara signalkedjan och nivåmätarna) och Lindras kattsiluett (`CatLogo`) |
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

AU och VST3 installeras automatiskt i `~/Library/Audio/Plug-Ins`. AAX hamnar osignerad i `Release/AAX (unsigned)` och
ingår inte i zip-filen förrän den är signerad (Pro Tools laddar bara signerade AAX-plugin).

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
- Bitexakt fördröjning när allt är avstängt, och att varje sektion ligger exakt på den rapporterade latensen, i båda
  ordningarna och i LOW LATENCY.
- Att kodeken håller bithastigheten, att lågpasset följer LAME:s tabell, att pre-echo växer med blocklängden och att
  avkodat + borttaget blir originalet.
- Joint stereo, paketförlust (Gilbert–Elliott) och jitter.
- Banden mot databladen: MOL och SOL, frekvensgången genom utjämningen, brus, distorsion mot inspelningsnivå och bias,
  och att referenstonen håller nivån inom 0,02 dB vid alla inspelningsnivåer (−12 till +24 dB), bias, band och däck.
- Hysteresmodellen (Jiles–Atherton): Langevinfunktionen och övertonerna mot en noggrann referens.
- Däcken: frekvensgång och svaj (vägt enligt IEC 60386), och att wow aldrig når utanför den korta fördröjningen i
  LOW LATENCY.
- Azimut (diskantförlusten och kamfiltret i mono), slitage (avståndsförlust enligt Wallace och avbrott) och
  generationer: brus och diskant per kopia.
- Klickfria byten av ordningen, inspelningsmätarens kalibrering och hur kodeken ändrar stereobredden.
- Kalibreringen (−24 till −8 dBFS) och emfasen: att avbetoningen tar ut förbetoningen exakt, också medan vreden rör sig.
- Slumpmässiga blockstorlekar, extrema nivåer, NaN i indata och CPU-belastning.

Plugintesterna kör pluginet som en DAW gör: parametrar, latens och latensläge, bypass och mix, nivåmatchning (också
för varje förinställning), alla samplingsfrekvenser, sparade inställningar och sessioner från 1.x, kalibreringen,
förinställningar, A/B, ångra (också för omkopplare), inskrivna värden, slumpmässig automation, signalkedjans två
ordningar, inspelningsmätarens tid och kalibrering, spektrumet och skärmbilder av gränssnittet i flera storlekar.

## Versioner

Versionsnumret står bara i `project()` i `CMakeLists.txt`. Pluginet och skripten läser det därifrån. Manualen och
LÄS MIG har det i klartext.

## Licens

Slitage är byggt med JUCE och licensierat under GNU Affero General Public License version 3 (se `LICENSE.md`).
