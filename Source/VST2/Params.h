// Params.h
// Parameter table shared by the VST wrapper, the editor and the preset store.
//
// Front-panel controls first, in the Level-Loc's left-to-right order (INPUT LEVEL,
// DISTANCE SELECTOR, the power toggle with its lamp), then the plugin strip (the
// rear INPUT / OUTPUT IMPEDANCE switches and the Devil-Loc Deluxe extras: CRUNCH,
// RELEASE, DARKNESS, MIX, plus OUTPUT), then BYPASS: the unit's MASTER CONTROL
// LEVEL-LOC / BYPASS switch, which bypasses this plugin only (never the host's
// bypass) and which presets leave alone. New parameters go on the end, so saved
// sessions and presets keep working.

#ifndef TBLL_PARAMS_H
#define TBLL_PARAMS_H

namespace tbll
{

enum Param
{
    kInputLevel = 0, kDistanceSel, kPower,
    kInImp, kOutImp, kCrunch, kReleaseSw, kDarkness, kMix, kOutput,
    kBypass,
    kNumParams
};

enum Kind { kDial, kDistKind, kOnOff, kImpKind, kRelKind, kDarkKind, kMixKind, kOutKind, kBypassSw };

const char* const kParamNames[kNumParams] = {
    "Input", "Distance", "Power",
    "In Imp", "Out Imp", "Crunch", "Release", "Darkness", "Mix", "Output",
    "Bypass"
};

const int kParamKind[kNumParams] = {
    kDial, kDistKind, kOnOff,
    kImpKind, kImpKind, kDial, kRelKind, kDarkKind, kMixKind, kOutKind,
    kBypassSw
};

const float kDefaults[kNumParams] = {
    0.4f,           // INPUT LEVEL 4
    0.5f,           // DISTANCE 12"
    1.0f,           // POWER on
    0.0f,           // INPUT IMPEDANCE LO
    0.0f,           // OUTPUT IMPEDANCE LO
    0.3f,           // CRUNCH 3
    0.0f,           // RELEASE SLOW (the circuit as drawn)
    0.0f,           // DARKNESS 0 (open)
    1.0f,           // MIX 10 (all wet)
    0.5f,           // OUTPUT 0 dB
    0.0f            // BYPASS off (LEVEL-LOC)
};

const int kDistCount = 3;

inline int stepIndex (float v, int count)
{
    const int r = (int) (v * (float) (count - 1) + 0.5f);
    return r < 0 ? 0 : (r > count - 1 ? count - 1 : r);
}
inline float stepValue (int i, int count) { return (float) i / (float) (count - 1); }

inline bool isOn (float v) { return v >= 0.5f; }

} // namespace tbll

#endif
