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
| `Source/update/` | Knappen Update: kollar efter nya versioner, kontrollerar signaturen och installerar |
| `Source/gui/` | Utseende (`LookAndFeel`: himmel, frostat glas och gel), rattar och knappar (`Controls`), displayerna (`Views`: kassetten med inspelningsmätaren, kodekens spektrum, den klickbara signalkedjan och nivåmätarna) och Lindras kattsiluett (`CatLogo`) |
| `Tests/` | `DspTests` (mätningar och WAV-exempel), `PluginTests` (processor och skärmbilder), `UpdateTests` (uppdateringar och signaturer), `HostTests` (laddar AU och VST3 som en DAW) |
| `Docs/` | Manualen (byggs in i pluginet) |
| `Installer/` | Installationsskript och LÄS MIG för zip-filen |
| `scripts/` | `make-release.sh` bygger, testar och packar; `publish-release.sh` lägger upp en ny version på GitHub; `make-update-key.sh` skapar nyckeln som uppdateringarna signeras med |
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
./build/SlitageUpdateTests_artefacts/Release/SlitageUpdateTests                    # uppdateringar, signaturer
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
ordningar, inspelningsmätarens tid och kalibrering, spektrumet, knappen Update och skärmbilder av gränssnittet i
flera storlekar.

Uppdateringstesterna kontrollerar versionsjämförelsen, signaturerna (också en gjord med openssl, som
`publish-release.sh` gör dem) och kontrollsummorna. De gör en hel uppdatering från en lokal kopia av releasesidan till
tillfälliga plugin-mappar och visar att en skadad, osignerad eller felaktig uppdatering avvisas utan att något ändras.
De kontrollerar också hur ofta pluginet frågar: högst en gång per dygn, efter ett misslyckat försök igen tidigast efter
en timme, och inte alls med den automatiska kollen avstängd.

## Uppdateringar och nya versioner

Pluginet kollar högst en gång om dagen om det finns en nyare version bland projektets releaser på GitHub. Då visas en
grön knapp, Update, i fönstret. Den som klickar ser vad som är nytt och kan installera direkt.

- Var pluginet kollar står i `releaseFeed` i `Source/update/UpdateConfig.h`, nu `https://github.com/banlukcodes/Slitage/releases`.
  Tomt betyder att knappen är avstängd.
- Varje release har filen `slitage-update.json` med version, filnamn och SHA-256 för zip-filen. Filen är signerad med en
  privat nyckel som bara finns på utvecklarens Mac: `~/Library/Application Support/Slitage Release/update-signing-key.pem`.
  Den publika nyckeln ligger i `Source/update/UpdateKey.h`. Pluginet installerar bara det som är signerat med nyckeln
  och har rätt kontrollsumma.
- Gör en säkerhetskopia av den privata nyckeln. Utan den måste alla installera nästa version för hand en gång.
- `scripts/make-update-key.sh` skapar nyckeln (en gång) och skriver `UpdateKey.h`.
- Versionsnumret står bara i `project()` i `CMakeLists.txt`. Pluginet och skripten läser det därifrån. Manualen och
  LÄS MIG har det i klartext.

Så släpper du en ny version:

```bash
./scripts/make-release.sh
git add -A
git commit -m "Slitage 2.1" -m "Det här är nytt: ..."
git tag -a v2.1.0 -m "Slitage 2.1"
./scripts/publish-release.sh
```

`publish-release.sh` kräver GitHub CLI (`brew install gh`, sedan `gh auth login`). Skriptet kontrollerar versionen,
taggen och nyckeln, skickar main och taggen till GitHub och skapar releasen med zip-filen och `slitage-update.json`.
Brödtexten i commit-meddelandet (det andra `-m`) blir "What's new" i pluginet, så skriv den för dem som ska uppdatera.
Sist hämtar skriptet uppdateringen från GitHub och installerar den i tillfälliga mappar, precis som pluginet gör
(`SlitageUpdateTests --live`). Dina egna plugin-mappar rörs inte.

## Licens

Slitage är byggt med JUCE och licensierat under GNU Affero General Public License version 3 (se `LICENSE.md`).
