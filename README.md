# TB Level-Loc (Mountain Lion)

A VST 2.4 plugin of the **Shure Level-Loc (Model M62 Audio Level Controller)**, built from its
schematic (`Docs/`) as a faithful recreation of the unit. 64-bit Intel,
Mac OS X 10.8.5 and later, for Pro Tools 11 through Blue Cat PatchWork. Personal, non-commercial use.

## Front panel (as on the unit)

| Control | What it does |
|---|---|
| **INPUT LEVEL** 0-10 | R1 50K pot (audio taper) into the Q9 FET gain cell: how hard the Level-Loc is driven, so how hard it crushes: it builds steadily from 1 and crushes heavily by 7 (on a drum loop, hits and room come about 15 dB closer together). 0 is off, as on the unit. |
| **DISTANCE SELECTOR** 6" or less / 12" / 18" or more | The divider feeding the detector: the level the unit holds. 6" holds the highest level, 18" the lowest (inverse-square spacing, -3.5 and -9.5 dB). |
| **Lamp and toggle** | Power. The lamp is lit while the unit is on and switched to LEVEL-LOC (S3 carries the battery feed). Power off passes the dry signal. |
| **MASTER CONTROL** LEVEL-LOC / BYPASS | The plugin's BYPASS: fades to the dry input (delay-matched), never touches the host's bypass, and presets leave it alone. |

## Plugin strip

| Control | What it does |
|---|---|
| **IMPEDANCE INPUT** LO / HI | S1 on the input transformer: LO steps the signal up (about 12 dB more drive) and stays brighter; HI is the high-Z winding. |
| **IMPEDANCE OUTPUT** LO / HI | S2 on the output transformer: HI is about 6 dB hotter, a little darker and earlier to saturate. |
| **OUTPUT** | Plugin trim, -12 to +12 dB. |
| **PRESETS** | SAVE, then a slot 1-8, then type a name and press Return. Shared by every instance, in `~/Library/Application Support/TB/TB Level-Loc/Presets.txt`. |

Stereo: two signal paths sharing one control voltage (linked), so the image holds; a mono source runs one path.

## The circuit, as read from the drawing

- **T1** input transformer, S1 LO / HI. **R1** 50K INPUT LEVEL with 33K: the source resistance of the gain cell.
- **Q9** JFET from the signal to AC ground (its source on the 10u bypass cap). Its gate is driven only from the
  detector (point C through 1M), with no drain-to-gate feedback, so the FET's even-order distortion is all
  there: the Level-Loc's grit.
- **Q1 / Q2** direct-coupled amplifier (2.7M, 1M with 680p, 100K, 3.3K load) on the 9 V battery; out through
  point **E**, **S3** and **T2**. The level the unit holds sits a few dB under its clipping point, so only a
  cold first hit reaches it.
- Release: voiced to pump (about 0.4 s, so the room comes up between hits). Program dependent: after
  sustained gross overdrive the store soaks up charge and holds the gain down for about 5 s.
- Detector fed back from the amplifier output (so it levels): 3.3K into the **DISTANCE SELECTOR** divider
  (12K, 22K, 5.6K / S4) to **D**, **Q3** and **Q4** gain stages, **Q5** phase splitter, **Q6 / Q7** full-wave peak
  detector charging the 2u store through 39R (fast attack), 1M discharge (about 2 s), back to the FET gate.
- The aux output (Q8) and the 28 V aux power input are not modelled.

## Estimates to tune by ear

All are named constants at the top of `Source/DSP/LevelLoc.cpp`.

| Constant | Value | Notes |
|---|---|---|
| `kVoltsPerUnit` | 0.25 V | 0 dBFS peak at the input: sets where on the INPUT LEVEL dial it starts crushing |
| `kStepLo` / `kStepHi` | 8 / 2 | T1 step-up on the LO / HI windings |
| `kBeta`, `kNVt`, `kVcOn` | 5 mA/V², 0.15 V, 1.2 V | Q9 FET: how deep it can go, how gradually it turns on (smoothness), and where |
| `kAmpGain`, `kRailPos/Neg`, `kAmpKnee` | 200, +4.0 / -3.4 V, 1.0 V | Q1 / Q2 gain and swing on 9 V |
| `kScGain` | 1.9 | Q3 / Q4 gain into the detector: sets the level held (lower = louder) |
| `kTap` | 0.335 / 0.668 / 1.0 | DISTANCE taps |
| `kAtkSec` | 3 ms | attack: 39R into the 2u store, current-limited by Q6 / Q7 |
| `kRelSec` | 0.5 s | release as heard: the pumping (1M alone would be 2 s) |
| `kSoakOn`, `kSoakUp`, `kSoakDn` | 1.45 V, 2 s, 6 s | gross overdrive holding the gain down afterwards |
| `kOutHi` | 2 | OUTPUT HI winding level |
| `kOutScale` | 0.2 | amplifier volts to the host: its clipping point lands near -2 dBFS |

Held levels at INPUT LEVEL 5 and above: about -6.5 dBFS at 6", -12 at 12", -15 at 18".

## Build

GitHub Actions builds on every push to `main`: Linux tests (DSP, presets, a mini VST host), then on the
Intel macOS runner the bundle (`scripts/build_vst_mac.sh`, minimum 10.8.5 checked in the binary), the host
test, the panel test with screenshots (published to the `gui-preview` branch) and the DSP tests.

## Install

1. Actions -> the latest run -> Artifacts -> **TB-LevelLoc-mountain-lion-vst**. Unzip it (twice).
2. Copy **TB Level-Loc.vst** to `/Library/Audio/Plug-Ins/VST/`.
3. Rescan in PatchWork.
