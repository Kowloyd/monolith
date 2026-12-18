# Third-party code

Both libraries are MIT-licensed (see each folder's LICENSE.txt), which is compatible
with any licence MONOLITH may get later (including AGPLv3).

| Folder | Source | Version | Use |
|---|---|---|---|
| `signalsmith-stretch/` | https://github.com/Signalsmith-Audio/signalsmith-stretch | commit 88061fd (2026-10-22) | Sample Synth TRANSFORM: time stretch, pitch, formant |
| `signalsmith-linear/` | https://github.com/Signalsmith-Audio/linear | 0.6.6 | FFT / STFT used by signalsmith-stretch |

Copied unchanged (only the files needed to build). `include/signalsmith-linear/` holds
one-line forwarding headers so `#include "signalsmith-linear/stft.h"` resolves.
No platform back-end (Accelerate, IPP, ...) is enabled: the portable code runs everywhere.
