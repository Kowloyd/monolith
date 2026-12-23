# MONOLITH — promjene

## 1.0.0 — sve faze iz plana

- Parametri u DAW-u grupisani po engine-u: Global, Engine One, Sound Events, Sample Synth, SuperSaw, Modulation.
  ID-jevi se ne mijenjaju, pa automatizacija i projekti ostaju isti.
- Alat `soak` (Faza 8): ubrzani test izdržljivosti kroz cijeli plugin, spectral freeze 10 minuta, cijena 8
  granularnih glasova. Uključuje se sa `-DMONOLITH_BUILD_SOAK=ON`.
- TESTING.md: koraci završnog testa za macOS / Logic, 24 sata, Windows i slušanje.
- Napomena: promjene u 1.0 nisu kompajlirane (dogovoreno: bez builda). Sve do v0.13 je provjereno.

## 0.13 — Faza 7: preseti i MIDI

- MIDI ruter: opseg tipki i MIDI kanal po engine-u (split, slaganje, poseban kanal po engine-u).
- Sound Events slojevi na Engine One, Sample Synth-u i SuperSaw-u (nota, kašnjenje, trajanje, velocity).
- Banke (folderi) i kategorije preseta, prozor PRESETS, izbor banke pri čuvanju.

## 0.12.2 — Faza 6b: SuperSaw po planu

- Do 16 pila, konfiguracije Classic / Wide / Dense / Asymmetric / Experimental / Custom (tabela koja se vuče mišem).
- DENSITY sa decimalama (bez klikova), SPREAD, RANDOM, PHASE RESET, FATNESS, high-pass koji prati tipke.
- Filteri LP / HP / BP 12 i 24 dB; nove MOD destinacije Width, Density, Pan, Random, Spread.

## 0.12.1 — analogna sekcija bez aliasa

- Zasićenje, drive i ladder filter Engine One rade sa 4× oversampling-om: alias −79 dB (ranije oko −45 dB).
- Brži `tanh` (4×, greška najviše 1e-4).

## 0.12 — Faza 6: SuperSaw

- Novi engine: unison pile (minBLEP), filter, envelope, Poly / Mono / Legato sa glide-om, MPE, kanal u mikseru,
  poseban izlaz, spektralni modul, preseti.

## 0.11 — Faza 5: Sample Synth, dio 2

- Granular (zrna, oblici, scan, spray, reverse).
- Transform: Stretch (dužina bez promjene visine, formanti; Signalsmith Stretch, MIT), Scan, Scrub, Fold, Morph.

## 0.10 — Faza 4: Sample Synth, dio 1

- Zone, petlje, round-robin, sinc interpolacija, učitavanje bez prekida zvuka, browser sa tagovima,
  relokacija uzoraka po sadržaju, filter i efekti.

## 0.9 i ranije

- Engine One (MATTER, analogna sekcija, ANALOG → BODY), Sound Events, mikser i posebni izlazi, limiter i reverb,
  filteri, modulaciona matrica, spektralni moduli, preseti, MPE, GUI u stilu dbx 160.
