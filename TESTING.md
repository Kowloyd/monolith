# MONOLITH 1.0 — završno testiranje (Faza 8)

Šta je već provjereno, šta treba da provjeriš ti, i kako. Za svaku tačku napiši OK, ili šta se desilo
(tačna poruka greške ili snimak ekrana).

## Već provjereno (Linux, v0.13)

- 355 testova DSP jezgra i 138 testova plugina, bez greške.
- pluginval, strogost 10, sample rate 44,1 / 48 / 96 / 192 kHz, blokovi 32–2048: SUCCESS.
- Sve faze iz plana: Engine One (MATTER, analogna sekcija, ANALOG → BODY), Sound Events, Sample Synth
  (zone, granular, transformacije), SuperSaw (6 konfiguracija, 16 pila), modulacija, spektralni moduli, mikser
  i posebni izlazi, MPE, MIDI ruter, preseti sa bankama i kategorijama.

U verziji 1.0 (poslije v0.13) su dodani grupisanje parametara po engine-u u DAW-u i alat `soak`.
**Ove dvije stvari nisu kompajlirane ni testirane** (po dogovoru: bez builda). Ako nešto od njih ne prođe build,
pošalji poruku greške i ispraviću.

## 1. Build na macOS-u (Apple Silicon)

```
cd monolith
cmake -S . -B build -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DMONOLITH_BUILD_SOAK=ON
cmake --build build --config Release
```

(Bez `-G Xcode` radi i običan Makefile build; Universal fajl dolazi od `CMAKE_OSX_ARCHITECTURES`.)

- [ ] build prolazi bez greške
- [ ] `./build/Tests/Release/monolith_tests` → `0 failures`
- [ ] `./build/Plugin/plugin_tests_artefacts/Release/plugin_tests` → `0 failures`

Kopiraj plugin:

```
cp -R build/Plugin/MONOLITH_artefacts/Release/AU/MONOLITH.component ~/Library/Audio/Plug-Ins/Components/
cp -R build/Plugin/MONOLITH_artefacts/Release/VST3/MONOLITH.vst3    ~/Library/Audio/Plug-Ins/VST3/
```

- [ ] `auval -v aumu Mnl1 Fone` → `AU VALIDATION SUCCEEDED`
  (kodovi iz `Plugin/CMakeLists.txt`: `PLUGIN_CODE` Mnl1, `PLUGIN_MANUFACTURER_CODE` Fone)

## 2. Logic Pro

- [ ] MONOLITH se pojavljuje u listi instrumenata (AU Instruments → fiftyONE3 → MONOLITH); ako ga nema, restartuj Logic
- [ ] GUI se otvara; logo gore lijevo, fiftyONE³ dolje desno; sve kartice rade
- [ ] svaki engine svira: MIDI TO → Engine One, Sample Synth (prevuci WAV u stranicu), SuperSaw, All Three Engines
- [ ] Sound Events: MIDI TO → Sound Events, kartica ENGINE LAYERS, uključi SuperSaw sloj
- [ ] preseti: BROWSE, učitaj nekoliko; SAVE u novu banku; ponovo učitaj
- [ ] automatizacija: u Logic-u vidiš parametre grupisane (Global, Engine One, Sound Events, Sample Synth,
      SuperSaw, Modulation); snimi automatizaciju jednog knoba i pusti je
- [ ] multi-out: u Logic-u instanciraj MONOLITH kao "Multi Output"; izlaz SuperSaw → "SuperSaw Out" i provjeri
      da se pojavljuje na svom kanalu u mikseru
- [ ] sačuvaj projekat, zatvori Logic, otvori projekat: zvuk, preseti i Sample Synth zone su tu
- [ ] MPE (ako imaš MPE kontroler): uključi MPE u izborniku pored ACTIVE; bend jedne note ne pomjera ostale
- [ ] CPU: Logic-ov CPU metar sa akordom od 8 nota na SuperSaw-u (Dense, 16 pila) i na Engine One

## 3. 24-satni test

**a) U Logic-u (pravi test):** napravi loop od 8 taktova sa notama za sva tri engine-a (MIDI TO → All Three Engines,
ili tri traga sa MIDI ruterom po kanalima), uključi Cycle i ostavi da svira 24 sata.
Ujutru: da li Logic još radi, ima li pucketanja, je li CPU isti kao na početku, je li zvuk isti.

**b) Ubrzano (`soak`, offline):**

```
./build/Plugin/soak_artefacts/Release/soak 24 512
```

24 sata zvuka renderuje najbrže što računar može (na M-seriji vjerovatno nekoliko sati), sa nasumičnim notama na
više kanala, MPE-om, sustain-om, presetima i promjenama parametara. Na kraju piše `ALL PASSED` ili spisak grešaka,
a izvještaj ostaje u `soak_report.txt`. Provjerava: nema NaN-a ni preskakanja 0 dBFS, nema zaglavljenih nota
(svakih 10 minuta zvuka), CPU i memorija ne rastu. Uz to: spectral freeze 10 minuta (stabilan nivo) i cijena
8 granularnih glasova. Za brzu probu: `soak 1`.

- [ ] `soak 24` → `ALL PASSED` (pošalji `soak_report.txt`)

## 4. Windows (ako ga koristiš)

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
build\Tests\Release\monolith_tests.exe
```

- [ ] build i testovi prolaze
- [ ] VST3 iz `build\Plugin\MONOLITH_artefacts\Release\VST3\` u `C:\Program Files\Common Files\VST3\` radi u tvom DAW-u

## 5. Slušanje

Ovo testovi ne mogu dokazati. Za svaki engine: zvuči li kako si zamislio?

- [ ] Engine One analog: "zvuči analogno, ne digitalno"
- [ ] SuperSaw: "širok, živ" — posebno DETUNE, MIX i SPREAD (krive su postavljene po mjerenjima, ne po sluhu)
- [ ] Sample Synth: Stretch na sporoj brzini, Morph između dva različita snimka
- [ ] fabrički preseti: koji su dobri, koji ne
