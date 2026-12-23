# MONOLITH

Hibridna radna stanica za filmski sound design, za ličnu upotrebu. **Verzija 1.0**: sve faze iz plana su urađene.

- **Engine One**: MATTER (fizička simulacija materijala), analogna sekcija (dva CEM-style oscilatora, sync, Poly-Mod,
  ladder filter) i način ANALOG → BODY.
- **Sample Synth**: zone, petlje, round-robin, granular i transformacije (Stretch, Scan, Scrub, Fold, Morph).
- **SuperSaw**: do 16 pila, šest konfiguracija, filteri LP/HP/BP.
- **Sound Events**: IMPACT, BOOM / SUB DROP, RISER, sa slojevima koji mogu svirati i sva tri engine-a.
- Mikser sa posebnim izlazom po engine-u, master limiter, spektralni modul u svakom engine-u, modulaciona matrica,
  MPE, MIDI ruter (opseg tipki i kanal po engine-u), preseti sa bankama i kategorijama.

Šta se mijenjalo po verzijama: [CHANGELOG.md](CHANGELOG.md). Završno testiranje na macOS-u / Logic-u, 24-satni test
i Windows: [TESTING.md](TESTING.md).

Jedan kod za sve platforme:

| Platforma | Formati |
| --- | --- |
| macOS (Apple Silicon + Intel, jedan Universal fajl) | AU, VST3, Standalone |
| Windows x64 | VST3, Standalone |
| Linux x64 | VST3, Standalone |

## Struktura

```
MONOLITH/
├─ Core/               DSP jezgro: čisti C++20, bez JUCE-a i bez OS koda (header-only)
├─ Engines/Matter/     MATTER: materijali, oblici, modalna sinteza, glasovi
├─ Engines/Analog/     analogna sekcija Engine One
├─ Engines/Events/     Sound Events (IMPACT, BOOM, RISER)
├─ Engines/Sample/     Sample Synth (zone, granular, transformacije)
├─ Engines/SuperSaw/   SuperSaw
├─ Plugin/             JUCE sloj: AU/VST3/Standalone, parametri, GUI, preseti, biblioteka uzoraka
├─ ThirdParty/         Signalsmith Stretch i Linear (MIT), sa licencama
├─ Tests/              testovi DSP-a i plugina (bez dodatnih biblioteka)
├─ Tools/render_cli/   renderuje MATTER demo u WAV, bez JUCE-a i bez DAW-a
├─ Tools/showreel/     demo kroz cijeli plugin (`showreel out.wav [supersaw]`)
├─ Tools/soak/         ubrzani test izdržljivosti (opciono, `-DMONOLITH_BUILD_SOAK=ON`)
└─ Tools/gui_snapshot/ renderuje GUI u PNG (opciono)
```

Jezgro i engine ne znaju za operativni sistem ni za JUCE; samo `Plugin/` zna. Zato se isti DSP kod
kompajlira i testira identično na sve tri platforme.

## Šta treba instalirati

- **CMake 3.22+** i **git** (JUCE se automatski preuzima pri prvom buildu, verzija 9.0.5)
- **macOS:** Xcode (ili samo Command Line Tools)
- **Windows:** Visual Studio 2022 sa "Desktop development with C++"
- **Linux (Ubuntu/Debian):**
  ```
  sudo apt install build-essential cmake git libasound2-dev libjack-jackd2-dev \
      libfreetype-dev libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev \
      libxext-dev libxinerama-dev libxrandr-dev libxrender-dev libxi-dev
  ```

## Build

Isti postupak na sve tri platforme, iz foldera `MONOLITH`:

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Prvi build traje duže jer preuzima i kompajlira JUCE.

Gotovi fajlovi su u `build/Plugin/MONOLITH_artefacts/Release/`:

- `VST3/MONOLITH.vst3`
- `AU/MONOLITH.component` (samo macOS)
- `Standalone/MONOLITH` (`MONOLITH.app` na macOS-u, `MONOLITH.exe` na Windowsu)

### Instalacija (kopiraj plugin)

| Sistem | VST3 | AU |
| --- | --- | --- |
| macOS | `~/Library/Audio/Plug-Ins/VST3/` | `~/Library/Audio/Plug-Ins/Components/` |
| Windows | `C:\Program Files\Common Files\VST3\` | — |
| Linux | `~/.vst3/` | — |

Na macOS-u, poslije kopiranja AU-a, Logic ponekad treba restart da ga vidi.
Plugin gradiš na svom računaru, pa ne treba ni potpisivanje ni notarizacija.

## Testovi i demo

```
cmake --build build --target monolith_tests render_cli
./build/Tests/monolith_tests
./build/Tools/render_cli/render_cli matter_demo.wav
```

(Na Windowsu su programi u `build\Tests\Release\` i `build\Tools\render_cli\Release\`.)

Testovi mjere stvarno ponašanje: frekvencije modova (na 44.1/48/96/192 kHz), raspad po materijalu,
da tijelo nikad ne dobija energiju, 300 nasumičnih kombinacija parametara, morph bez klikova,
determinizam, **nijednu alokaciju memorije u audio niti**, ograničenje polifonije i soft-clip zaštitu.

### Testovi plugin sloja

```
cmake --build build --target plugin_tests
./build/Plugin/plugin_tests_artefacts/Release/plugin_tests
```

Provjeravaju sam plugin bez DAW-a: MIDI note (i u pravom uzorku unutar bloka), MIDI TO, uključivanje i volumen
engine-a, posebne izlaze i povratak na Main kad je izlaz isključen u DAW-u, da master nikad ne pređe −1 dBFS,
čuvanje i vraćanje projekta (i starog v0.2 projekta), sample rate 44.1–192 kHz sa blokovima 1–4096,
te otvaranje/zatvaranje GUI-ja, sve stranice i EDIT prozor.

### pluginval (nezavisna provjera)

[pluginval](https://github.com/Tracktion/pluginval) je besplatan alat koji plugin testira kao DAW. Ne ugrađuje se u
plugin, samo se pokrene:

```
pluginval --strictness-level 10 --sample-rates 44100,48000,96000,192000 \
          --block-sizes 32,64,128,256,512,1024,2048 <putanja>/MONOLITH.vst3
```

Na Macu provjeri i AU: `pluginval --strictness-level 10 ~/Library/Audio/Plug-Ins/Components/MONOLITH.component`
(ovo uključuje i Appleov `auval`).

## MATTER — kontrole

| Kontrola | Šta radi (fizički) |
| --- | --- |
| Material A / B | 9 materijala: brzina talasa, zakon prigušenja, tvrdoća kontakta, hrapavost |
| Material Morph | prelaz A → B kroz fizičke parametre (ne filterom) |
| Shape | Bar, Plate, Membrane, Shell, Block — različiti setovi modova |
| Hardness | trajanje kontakta udarača: mekani malj ↔ tvrdi metal |
| Position | mjesto udarca: mijenja koje modove pogađaš |
| Size | veličina tijela (+12 = oktavu niže) |
| Damping | brže/sporije gašenje |
| Release | prigušenje rukom kad pustiš tipku |
| Width | stereo raspored modova |
| Quality | 32 / 64 / 128 modova po glasu |

MIDI: nota = veličina tijela, velocity = sila udarca, pitch bend ±2 polutona, sustain pedal drži.

## Mikser i izlazi

- Svaki engine ima svoj **VOLUME** potenciometar, ON/OFF taster, pan i širinu; **MASTER** je u zaglavlju.
- Master lanac: volumen → limiter sa lookahead-om (−1 dBFS) → zaštita od klipovanja (ne aktivira se u praksi).
- **Posebni izlazi:** plugin ima glavni stereo izlaz i po jedan stereo izlaz za Engine One, SuperSaw i Sample Synth.
  U DAW-u uključi multi-output verziju (u Logic-u: *Multi-Output* instanca), pa za Engine One izaberi
  `ENGINE ONE OUT = Engine One Out` (isto za `OUTPUT` kanala Sample Synth i SuperSaw).

## MOD — modulacija

Svaki slot matrice: **izvor → cilj → količina** (−100 % do +100 %; dupli klik vraća na 0).

- Izvori: LFO 1, LFO 2, Mod Env, Velocity, Note (C3 = 0), Mod Wheel (CC1), Aftertouch, Expression (CC11),
  Random (nova vrijednost na svaku notu).
- Ciljevi: E1 Cutoff (±5 oktava), E1 Resonance, E1 Drive, E1 Morph, E1 Damping (±2 oktave trajanja),
  E1 Size (±24 polutona), E1 Position, E1 Volume (±24 dB), E1 Pan, Events Volume (±24 dB), LFO 1 Rate, LFO 2 Rate.
- Više slotova na isti cilj se sabira. Modulacija se računa svakih 16 uzoraka i ne pravi klikove.
- Filter je zajednički za cijeli Engine One (posle tijela, prije miksera); Key Track prati posljednju odsviranu notu.

Demo kroz cijeli plugin: `./build/Plugin/plugin_render_artefacts/Release/plugin_render demo.wav`

## SPECTRAL — spektralna obrada

Svaki engine ima svoj modul (FFT sa phase vocoder-om). Isključen ne radi ništa i ne troši procesor.

| Kontrola | Šta radi |
|---|---|
| ON | uključuje modul (meki prelaz, bez klika) |
| FREEZE | zamrzne trenutni spektar u beskonačan dron |
| MIX | odnos suvog i obrađenog zvuka |
| BLUR | razmazuje spektar kroz vrijeme (spektralni "reverb", do ~1,5 s) |
| SHIFT | pomjera sve parcijale za ±24 polutona (bez promjene trajanja) |
| CONTRAST | izoštrava harmonike naspram šuma |
| TILT | spektralni filter, ±6 dB po oktavi oko 1 kHz |

- Kad je uključen, obrađeni zvuk kasni jedan FFT kadar (~43 ms). To se namjerno ne prijavljuje DAW-u, da instrument
  ostane svirljiv uživo; suvi dio u MIX-u je poravnat sa obrađenim.
- SHIFT drži nivo u granici od 1 dB od −12 do +19 polutona. Kod velikog pomaka naniže na niskim tonovima susjedni
  parcijali se stapaju i nivo pada (granica rezolucije FFT-a).
- Modulacija: E1 / Events Spec Shift (±24 polutona) i Spec Blur su ciljevi u matrici.

Demo: `plugin_render spektral.wav spectral`

## PRESETI

Traka na dnu: `<` i `>` listaju, padajući meni bira, **SAVE** čuva.

- **Patch** čuva cijeli zvuk: oba engine-a, filter, spektralne module, modulaciju i mikser. Ne dira
  izbor izlaza (Main / Engine One Out), jer je to podešavanje tvog DAW projekta.
- **Engine One** čuva samo Engine One (tijelo, filter, spektralni modul). **Sound Events** samo događaje.
  Tako možeš zamijeniti zvuk jednog engine-a, a ostalo ostaje kako jeste.
- Pri učitavanju se postavlja svaki parametar tog opsega: šta preset ne sadrži vraća se na podrazumijevano,
  pa stari preset zvuči isto kao kad je sačuvan. Nepoznati parametri iz novijih verzija se preskaču.
- Fabrički preseti: Init, Steel Cathedral, Glass Shimmer, Dark Plate Drone, Wooden Pulse, Velocity Gong,
  Impact Slam, Sub Drop Abyss, Spectral Riser (patch); Ceramic Bells, Rubber Thud (Engine One); Glass Impact (Sound Events).
- Tvoji preseti su obični tekstualni fajlovi `.monolith` u `Documents/MONOLITH/Presets`
  (meni → "Open preset folder…"). Možeš ih kopirati, slati ili brisati ručno.
- Fabrički patch preseti su i "programi" u DAW-u (Logic: meni preseta plugin-a).

## ENGINE ONE — analogna sekcija (Faza 3)

Na stranici ENGINE ONE: **SOURCE** bira šta svira, tasteri **MATTER / ANALOG** biraju koji dio vidiš.

| Source | Šta svira |
|---|---|
| Matter | samo MATTER tijelo (kao do sada; stari projekti se otvaraju ovako) |
| Analog | samo analogna sekcija |
| Analog > Body | analogni ton pobuđuje MATTER tijelo ("gudalo na metalu") |
| Layer | oba paralelno |

**Oscilatori (×2, CEM3340 stil, originalni kod):** saw, triangle i pulse iz istog saw jezgra, mogu zajedno;
PW 5–95 %; octave, semitone, fine; hard sync (Osc 1 resetuje Osc 2). Svaki skok talasa je ispravljen tabelarnim
BLEP/BLAMP-om: izmjereno je da su alias proizvodi ispod −80 dB za ton od 2 kHz na 48 kHz, i sa sync-om i PWM-om;
visina je tačna na ±1 cent (drift isključen). Cijena je 16 uzoraka (0,3 ms) kašnjenja oscilatora.

**Mikser:** Osc 1, Osc 2, sub (kvadrat −1 ili −2 oktave), šum (bijeli/roze), blaga saturacija.
**Poly-Mod:** Osc 2 → visina i PW Osc 1 i cutoff (audio brzinom); filter envelope → visina i PW Osc 1.
**Filter i pojačalo (po glasu):** ladder 24 dB/okt sa rezonancom (do samooscilacije) i drive-om, key tracking,
ADSR za filter i za amplitudu, osjetljivost na velocity. **Karakter:** drift visine 0–10 centi po oscilatoru,
sitna asimetrija PW po glasu, slobodna faza ili reset na noti, stereo spread između glasova. 16 glasova.

**Analog > Body:** BODY DRIVE zasićuje ton koji ulazi u tijelo, DIRECT vraća dio čistog analognog tona,
STRIKE ostavlja malo udarca samog tijela. Nivo tijela automatski prati ton koji ga pobuđuje (rezonantno tijelo
bi inače ton na svom modu pojačalo i hiljadu puta); kad analogna nota završi, tijelo dozvoni prirodno.

MPE radi i za analogne glasove (bend po noti; pritisak otvara filter te note do 2 oktave).
U matrici su novi ciljevi: E1 Analog Cutoff, E1 Analog PW, E1 Osc 2 Pitch.
Novi fabrički preseti: Analog Brass, Sync Lead, Poly-Mod Bell, Bowed Steel, Glass Bow Pad,
Prophet Over Bell, Analog Bass (Engine One).

## SAMPLE SYNTH (Faza 4: zone i reprodukcija)

Tvoji snimci kao materijal: kartica **SAMPLE SYNTH**.

- **Browser** (lijevo): folderi biblioteke (podrazumijevano `Documents/MONOLITH/Samples`, dugme FOLDER + dodaje
  još), pretraga po imenu ili tagu, TAGS, PLAY / STOP za preslušavanje, LOAD (zamijeni) i ADD ZONE (dodaj).
  Fajlove možeš i prevući na stranicu: jedan fajl pokrije cijelu klavijaturu, više fajlova ide na tipke od C1 naviše.
- **Formati**: WAV, AIFF, FLAC (i Ogg); 16 / 24-bit i 32-bit float; mono i stereo.
- **PLAY**: waveform sa markerima START (S), END (E) i LOOP (L, L) koje vučeš mišem; zona: KEY LO/HI, ROOT, VEL LO/HI,
  ROUND R. (zone iste grupe se smjenjuju), TUNE, GAIN, X-FADE petlje; LOOP Off / Forward / Ping-Pong / Until Release;
  NORMALISE (vrh na −0,3 dBFS, bez diranja fajla), TRIM (start/end na −60 dBFS), REMOVE.
- **Reprodukcija**: interpolacija Linear / Cubic / Sinc (16 tačaka; pri dizanju tona sama spušta cutoff, pa nema
  aliasa); ADSR, velocity, transpose, fine, start offset; MPE bend po noti; 32 glasa.
- **FILTER / FX**: filter (LP/HP 12 i 24, BP, notch, ladder) sa drive-om i key tracking-om; distorzija
  Soft / Hard / Fold / Tube sa mix-om; smanjenje bita; smanjenje sample rate-a.
- **SPECTRAL**: sopstveni spektralni modul sa ON/OFF, kao i ostali engine-i.
- **MIDI TO**: nove opcije *Sample Synth* i *Engine One + Sample Synth*. U mikseru Sample Synth ima svoj kanal i
  poseban izlaz "Sample Synth Out".

**Kako se čuvaju uzorci:** u projektu i u presetu stoji putanja + otisak sadržaja (hash) + trajanje, nikad sam zvuk.
Ako fajl premjestiš ili preimenuješ, MONOLITH ga nalazi po otisku u folderima biblioteke (i u starom folderu) i
zapamti novu putanju. Fajl koji nema nigdje prijavljuje se na waveform-u; ostale zone sviraju dalje.
Preset opseg **Sample Synth** čuva samo Sample Synth; **Patch** čuva i njega. Fabrički preseti nemaju uzorke, pa
ne diraju one koje si učitao.

Provjereno testovima: na root noti reprodukcija je bit-identična izvoru (i kroz cijeli plugin, uz kašnjenje
limitera, razlika ispod 1e-5); visina tačna na 0,5 centi i između 44,1 i 48 kHz; učitavanje fajla od 60 s ne
usporava audio (najsporiji blok 0,3 ms od 10,7 ms budžeta); fajl se nalazi po putanji ili po otisku.

### GRANULAR i TRANSFORM (Faza 5)

Izbor **Mode** (na karticama GRANULAR i TRANSFORM, i u EDIT prozoru) određuje kako zone sviraju:

| Mode | Šta radi | Glavne kontrole |
|---|---|---|
| Classic | snimak kako je snimljen | PLAY kartica |
| Granular | oblak zrna iz snimka | Position, Scan, Spray, Size, Density, Pitch Rnd, Pan Spread, Reverse, Grain Shape |
| Stretch | dužina nezavisna od visine; pomjeranje formanta | Speed (0,05×–4×), Formant (±24 st), Formant Keep |
| Scan | jedan okvir snimka postaje talasni oblik na visini tipke | Position, Scan Frame (5–200 ms) |
| Scrub | glava prati Position sa inercijom, kao traka pod prstom; tiho kad miruje | Position, Inertia |
| Fold | svira na visini tipke i okreće se na Position ± Fold Width | Position, Fold Width |
| Morph | spektralni prelaz između izabrane zone i sljedeće zone | Morph (0 = ova, 1 = sljedeća) |

Nove MOD destinacije: **Sample Morph** i **Sample Stretch Speed**; *Sample Start / Position* pomjera i poziciju za
Granular, Scan, Scrub i Fold. Stretch, Scan i Morph koriste 8 unaprijed pripremljenih procesora: najviše 8 takvih
nota istovremeno (deveta se ne pokreće), a audio nit nikad ne alocira memoriju.

Provjereno testovima: Stretch na 0,5× traje duplo duže a visina ostaje unutar 5 centi; +12 st daje tačno oktavu;
nota počinje odmah (bez kašnjenja procesora); Scan svira na frekvenciji tipke i ne pravi alias (tabela ciklusa je
frekvencijski ograničena); Scrub ćuti kad pozicija miruje; Fold ostaje u zadatom opsegu; Morph 0 / 1 daje čistu
zonu A / B, a 0,5 obje; nijedan način ne alocira memoriju (ni pri note-on ni pri pomjeranju parametara);
8 Stretch glasova troši oko 13 % jednog jezgra (Linux test mašina).

Stretch koristi **Signalsmith Stretch** (MIT licenca, u `ThirdParty/`); ostalo je naš kod.

## SUPERSAW (Faza 6)

Kartica **SUPERSAW**. Lijevo je prikaz unisona iz stvarnih vrijednosti engine-a: svaki stubić je jedna pila
(položaj = detune, visina = glasnoća), tačke ispod pokazuju gdje je koja pila u stereu.

- **OSC — raspored pila**
  - CONFIG: *Classic* (gušće oko centra, jača centralna pila), *Wide* (širi detune, puni stereo), *Dense* (uzak detune,
    mnogo pila: "zid"), *Asymmetric* (više pila iznad nego ispod), *Experimental* (pozicije iz seed-a; SPREAD = koliko
    nasumično), *Custom* (tvoja tabela: u prikazu vučeš stubić lijevo/desno za detune, gore/dolje za glasnoću).
  - DENSITY 1–16 pila, i sa decimalama: nova pila se uključuje postepeno, bez klikova.
  - DETUNE (do ±100 centi na krajevima), SPREAD (oblik krive: od linearne do skupljene oko centra), MIX (centar prema
    ostalima), WIDTH (stereo), RANDOM (nasumična faza i detune po noti), DRIFT, PHASE RESET (sve pile kreću od iste faze).
- **TONE**: OCTAVE / SEMITONE / FINE, FATNESS (pila oktavu niže + blago zasićenje), SUB (kvadrat 1 ili 2 oktave niže),
  NOISE, GLIDE, VOICES (Poly 16 / Mono / Legato), KEY HIGH-PASS (high-pass na pilama koji prati tipku: čist bas).
- **FILTER / AMP**: LP 24, LP 12, HP 12, HP 24, BP 12, BP 24; rezonanca, DRIVE, KEY TRACK, ENV AMOUNT, VELOCITY;
  filter envelope i amp envelope (ADSR).
- **SPECTRAL**: sopstveni spektralni modul sa ON/OFF. U mikseru SuperSaw ima svoj kanal i izlaz "SuperSaw Out".
- **MIDI TO**: *SuperSaw*, *Engine One + SuperSaw*, *All Three Engines*.
- MOD destinacije: Saw Detune, Mix, Cutoff, Pitch, Volume, Width, Density, Pan, Random / Phase, Spread.
- Preseti: opseg **SuperSaw** (čuva i Custom tabelu); fabrički: Supersaw Lead, Hyper Wall (Dense 16), Saw Pluck,
  Glide Lead (Asymmetric), Bells Over Saws (Wide, sloj sa Engine One), Unison Bass, Retrigger Stab.

Kvalitet zvuka: pile su frekvencijski ograničene (minBLEP); svi filteri u glasu su linearni, pa ne prave alias;
DRIVE i FATNESS zasićenje rade na zbiru glasova sa 4× oversampling-om. (Plan je tražio zasićenje *prije* filtera;
prije linearnog filtera ono bi po glasu pravilo alias ili tražilo 32 oversampling kanala, pa je postavljeno poslije.)
Glasnoća ostaje ista kad mijenjaš DENSITY, DETUNE ili MIX (mijenja se boja, ne nivo).

Provjereno testovima: alias ispod −80 dB (pila 2 kHz), sa DRIVE 50 % ispod −60 dB; A4 = 440 Hz; glasnoća u 1,5 dB
za 1–16 pila; svih 6 konfiguracija normalizovano; DENSITY 4,999 → 5,001 bez čujne promjene, prelaz 1 → 16 bez
klikova; LP/HP/BP rade kako treba; PHASE RESET, RANDOM, FATNESS; mono / legato / glide; akord od 8 nota u Dense sa
16 pila: oko 6 % jednog jezgra (cilj iz plana: ispod 10 %); 16 × 16 pila bez alokacije memorije.

## MIDI RUTER, EVENT SLOJEVI, BANKE (Faza 7)

**MIDI ruter.** MIDI TO bira koji engine-i slušaju; svaki engine još ima svoj opseg tipki (KEY LOW / KEY HIGH) i
MIDI kanal (Omni ili 1–16), u EDIT → CHANNEL tog engine-a. Mikser ispod svakog kanala ispisuje opseg i kanal.
- Split: npr. Engine One C-2–B2, SuperSaw C3–G8, MIDI TO *All Three Engines*. Preklopljeni opsezi = slaganje.
- Kanal: npr. Engine One na kanalu 1, SuperSaw na kanalu 2 (dva MIDI traga u DAW-u, jedna instanca).
- Note-off poštuje kanal, ali ne opseg (ako promijeniš opseg dok držiš notu, ona se ipak ugasi).
- Sa uključenim MPE-om filter kanala se preskače (MPE note dolaze na kanalima 2–16); opseg tipki i dalje važi.
- Pitch bend, sustain i ostali kontroleri idu svim engine-ima.

**Sound Events slojevi na engine-ima.** Na stranici EVENTS, kartica ENGINE LAYERS (i EDIT → LAYER E1 / SAMPLE / SAW):
svaki event može da odsvira i notu na Engine One, Sample Synth-u i SuperSaw-u, njihovim trenutnim zvukom.
NOTE (pomak od tipke koju sviraš, ±48 st), DELAY (0–4 s), LENGTH (0,05–10 s), VELOCITY. Primjer: udarac iz
generatora + SuperSaw "braam" oktavu niže sa 150 ms kašnjenja. Te note ne diraju note koje sviraš sa klavijature,
a ponovljeni eventi ne ostavljaju zaglavljene note.

**Banke i kategorije.** BROWSE pored SAVE otvara prozor PRESETS: kolone BANK, CATEGORY, PRESETS i filter po tipu
(Patch, Engine One, Sound Events, Sample Synth, SuperSaw); dvoklik ili LOAD učitava. Banka je folder u folderu preseta
(`Documents/MONOLITH/Presets/<banka>/`); fajlovi direktno u folderu su banka *User*, ugrađeni su *Factory*.
SAVE ima polje **Bank** (upiši novo ime za novu banku). Kombinacije engine-a čuva *Patch* (sve, osim izbora izlaza).

Provjereno testovima: split po tipkama, kanali i note-off po kanalu; event sloj na SuperSaw-u svira +12 st, tek poslije
kašnjenja, i gasi se poslije trajanja; brzo ponavljanje eventa na sva tri engine-a bez zaglavljenih nota; MPE bend
pomjera samo svoju notu na SuperSaw-u i Sample Synth-u (Engine One je provjeren u 0.8); banke, kategorije, čuvanje
u banku, Factory je samo za čitanje.

## MPE

Izbornik u zaglavlju: **MPE Off / ±24 / ±48 / ±96** (opseg pitch bend-a po noti; većina MPE kontrolera
koristi ±48). Raspored je standardna donja zona: kanal 1 je glavni (pedala, mod wheel, zajednički bend ±2),
kanali 2–16 nose po jednu notu.

- **Bend po noti**: svaka nota u Engine One klizi posebno; ista tipka na drugom kanalu ostaje gdje jeste.
- **Pritisak po noti**: jači pritisak drži tijelo da zvoni duže (do 4×). Pritisak ide i u matricu kao
  izvor *Aftertouch*.
- **Timbre / slide (CC74)**: novi izvor u matrici, *Timbre (CC74)* — radi i sa običnim kontrolerima.
- Polifonični aftertouch i bez MPE-a produžava zvonjenje pritisnute note.
- Sound Events ostaju "one-shot" događaji: MPE izraz po noti važi za Engine One.

## Napomene

- Analogna sekcija (od 0.12.1): zasićenje miksera, drive i ladder filter rade sa 4× oversampling-om. Alias pile od
  2 kHz kroz cijeli glas: −79 dB (ranije oko −45 dB), sa DRIVE 50 % −58 dB. Zvuk preseta se malo mijenja, i to samo
  na visokim notama (nestaju neharmonični tonovi). 16 analognih glasova troši oko 16 % jednog jezgra.
- Licence: za ličnu upotrebu sve je besplatno (JUCE pod AGPLv3, VST3 SDK pod MIT, Signalsmith Stretch i
  Signalsmith Linear pod MIT; tekstovi licenci su u `ThirdParty/`). Ako MONOLITH
  ikad daješ drugima, prvo treba ponovo pregledati licence.
- Druga JUCE verzija: `-DMONOLITH_JUCE_TAG=<oznaka verzije>`, ili lokalni JUCE: `-DMONOLITH_JUCE_PATH=/putanja/do/JUCE`.
- Vrijednosti materijala u `Engines/Matter/include/monolith/matter/Materials.h` su početne vrijednosti za
  podešavanje po sluhu.
