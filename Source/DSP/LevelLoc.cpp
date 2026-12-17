// LevelLoc.cpp
// See LevelLoc.h for the circuit. Values read from the drawing are marked (drawing);
// everything else is a named estimate, listed in the README, to be tuned by ear.

#include "LevelLoc.h"

#include <cmath>
#include <cstring>

namespace tbll
{

const double LevelLoc::kVoltsPerUnit = 0.4;     // 0 dBFS peak = 0.4 V (about -6 dBu): a hot mic / line feed

namespace
{
    // ---- Input transformer T1 (S1)
    const double kStepLo   = 8.0;      // LO impedance winding: 150 R mic up to the FET's ~10K (estimate)
    const double kStepHi   = 2.0;      // HI impedance winding: high-Z mic, little step-up (estimate)
    const double kInLpLo   = 40000.0;  // HF roll-off of each winding (estimate)
    const double kInLpHi   = 16000.0;
    const double kInSatV   = 1.2;      // small mic transformer core: saturates early at low frequencies
    const double kInSatAmt = 0.02;

    // ---- INPUT LEVEL pot and gain cell
    const double kR33K   = 33000.0;    // (drawing)
    const double kR1     = 50000.0;    // R1 50K INPUT LEVEL (drawing)
    const double kBeta   = 1.5e-3;     // Q9 JFET, A/V^2 (estimate)
    const double kNVt    = 0.045;      // slope factor x thermal voltage near pinch-off (estimate)
    const double kVcOn   = 0.8;        // control volts where the FET starts to conduct (estimate)
    const double kVMin   = 0.03;       // bounds the even-order term near pinch-off (estimate)
    const double kFetDist = 1.0;       // 1 = no gate feedback at all (drawing: none)

    // ---- Q1 / Q2 amplifier on the 9 V battery
    const double kAmpGain  = 30.0;     // closed-loop gain (estimate)
    const double kRailPos  = 3.6;      // Q2 collector swing on 9 V, 3.3K load (estimate)
    const double kRailNeg  = 2.9;
    const double kAmpKnee  = 0.9;
    const double kAmpH2    = 0.04;     // single-ended stage: even harmonic per volt
    const double kAmpLpHz  = 28000.0;  // 680p across the 1M feedback with the stage's open-loop limit
    const double kAmpHpHz  = 18.0;     // 2u output coupling

    // ---- Detector (DISTANCE SELECTOR, Q3-Q7, 2u store)
    // Taps of the divider, read as inverse-square mic distance: 18" full, 12" -3.5 dB, 6" -9.5 dB
    const double kTap[kNumDistances] = { 0.335, 0.668, 1.0 };
    const double kScGain   = 8.0;      // Q3 / Q4 gain into the detector (estimate, sets the level held)
    const double kScRail   = 4.0;      // Q4 swing on 9 V
    const double kVbe      = 0.6;      // Q6 / Q7 base-emitter drop
    const double kScHpHz   = 30.0;     // 2u into 4.7K and Q3's bias
    const double kScLpHz   = 9000.0;   // .001 on Q3
    const double kAtkSec   = 0.0004;   // 39 R into the 2u store through the transistors (estimate)
    const double kRelSlow  = 2.0;      // 2u x 1M (drawing)
    const double kRelFast  = 0.25;     // Devil-Loc Deluxe FAST (estimate)
    const double kMemUp    = 2.5;      // memory builds while limiting hard (estimate)
    const double kMemDn    = 15.0;     // ... and fades slowly: long releases up to ~20 s
    const double kMemShare = 0.95;     // the store relaxes towards this share of the memory
    const double kFastScale = 0.15;    // FAST scales the memory times too
    const double kVcMax    = kScRail - kVbe;

    // ---- Crunch, output transformer T2 (S2), Darkness
    const double kCrunchMaxDb = 30.0;
    const double kOutRail  = 3.0;      // output stage swing driven by Crunch (estimate)
    const double kOutKnee  = 1.2;
    const double kOutH2    = 0.06;
    const double kOutLo    = 1.0;      // LO output winding (reference level)
    const double kOutHi    = 2.0;      // HI output winding: +6 dB (estimate)
    const double kOutSatV  = 3.5;
    const double kOutSatAmt = 0.015;
    const double kOutScale = 0.25;     // output stage volts -> host (its rail lands near -2.5 dBFS)
    const double kDarkOpen = 20000.0;
    const double kDarkMin  = 800.0;

    inline double clampd (double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
    inline double softplus (double u)
    {
        if (u > 30.0) return u;
        if (u < -30.0) return std::exp (u);
        return std::log (1.0 + std::exp (u));
    }
    // Soft asymmetric transistor clipping with an even harmonic
    inline double transistor (double x, double pos, double neg, double knee, double h2)
    {
        x += h2 * x * x;
        if (x >= 0.0)
        {
            const double k = pos - knee;
            return x <= k ? x : k + knee * std::tanh ((x - k) / knee);
        }
        const double k = neg - knee;
        return -x <= k ? x : -(k + knee * std::tanh ((-x - k) / knee));
    }
    inline double audioTaper (double v)
    {
        v = clampd (v, 0.0, 1.0);
        return (std::exp (4.394 * v) - 1.0) / (std::exp (4.394) - 1.0);
    }
}

//==============================================================================
void Transformer::setup (double hpHz, double lpHz, double satVolts, double satAmount, double fs)
{
    hp.highpass (hpHz, fs);
    lp.lowpass (lpHz < 0.45 * fs ? lpHz : 0.45 * fs, fs);
    leak = 1.0 - 2.0 * kPi * 5.0 / fs;
    phiScale = 2.0 * kPi * 50.0 / fs;
    satK = satAmount;
    satV2 = satVolts * satVolts;
}

void Channel::reset()
{
    inXfmr.reset(); outXfmr.reset();
    ampLp.reset(); ampHp.reset(); scHp.reset(); scLp.reset(); outDc.reset(); dark.reset();
    lastGain = 1.0; rect = 0.0;
    up.reset(); down.reset();
}

//==============================================================================
LevelLoc::LevelLoc()
    : fs (44100.0), fs4 (176400.0), distance (kDist12), inHi (false), outHi (false), fast (false),
      inT (0.1), inG (0.1), crT (1.0), crG (1.0), mixT (1.0), mixG (1.0), outT (1.0), outG (1.0),
      darkHzT (kDarkOpen), darkHz (kDarkOpen), smK (0.001), darkCount (0),
      vc (0.0), mem (0.0), atkK (0.1), relK (1e-5), memUpK (1e-6), memDnK (1e-6),
      tap (kTap[kDist12]), inStep (kStepLo), outStep (kOutLo), rs (kR33K), tapT (kTap[kDist12]), inStepT (kStepLo), outStepT (kOutLo), dryPos (0), wasStereo (false)
{
    setInputLevel (0.5); setCrunch (0.3); setMix (1.0); setOutput (0.5); setDarkness (0.0);
    prepare (44100.0);
}

void LevelLoc::prepare (double sampleRate)
{
    fs = sampleRate > 1000.0 ? sampleRate : 1000.0;
    fs4 = fs * 4.0;
    smK = 1.0 - std::exp (-1.0 / (0.02 * fs));
    atkK = 1.0 - std::exp (-1.0 / (kAtkSec * fs4));
    configure();
    setFastRelease (fast);
    reset();
}

void LevelLoc::reset()
{
    for (int c = 0; c < 2; ++c) ch[c].reset();
    vc = 0.0; mem = 0.0;
    inG = inT; crG = crT; mixG = mixT; outG = outT; darkHz = darkHzT;
    tap = tapT; inStep = inStepT; outStep = outStepT;
    std::memset (dryLine, 0, sizeof (dryLine));
    dryPos = 0;
    for (int c = 0; c < 2; ++c) ch[c].dark.lowpass (clampd (darkHz, 20.0, 0.45 * fs4), 0.7071, fs4);
}

void LevelLoc::configure()
{
    inStepT = inHi ? kStepHi : kStepLo;
    outStepT = outHi ? kOutHi : kOutLo;
    for (int c = 0; c < 2; ++c)
    {
        Channel& h = ch[c];
        h.inXfmr.setup (25.0, inHi ? kInLpHi : kInLpLo, kInSatV, kInSatAmt, fs4);
        h.outXfmr.setup (outHi ? 35.0 : 25.0, outHi ? 30000.0 : 45000.0, kOutSatV * outStepT, kOutSatAmt, fs4);
        h.ampLp.lowpass (clampd (kAmpLpHz, 1.0, 0.45 * fs4), fs4);
        h.ampHp.highpass (kAmpHpHz, fs4);
        h.scHp.highpass (kScHpHz, fs4);
        h.scLp.lowpass (clampd (kScLpHz, 1.0, 0.45 * fs4), fs4);
        h.outDc.highpass (5.0, fs4);
    }
}

//==============================================================================
double LevelLoc::inputLevelGain (double v) { return audioTaper (v); }
double LevelLoc::crunchDb (double v)       { return kCrunchMaxDb * clampd (v, 0.0, 1.0); }
double LevelLoc::darknessHz (double v)     { return kDarkOpen * std::pow (kDarkMin / kDarkOpen, clampd (v, 0.0, 1.0)); }
double LevelLoc::outputDb (double v)       { return -12.0 + 24.0 * clampd (v, 0.0, 1.0); }

void LevelLoc::setInputLevel (double v)
{
    v = clampd (v, 0.0, 1.0);
    inT = audioTaper (v);
    // the gain cell sees 33K plus the pot's wiper resistance
    const double rp = kR1 * v * (1.0 - v);
    rs = kR33K + rp;
}
void LevelLoc::setDistance (int d)         { distance = d < 0 ? 0 : (d >= kNumDistances ? kNumDistances - 1 : d); tapT = kTap[distance]; }
void LevelLoc::setInputImpedance (bool hi) { if (hi != inHi) { inHi = hi; configure(); } }
void LevelLoc::setOutputImpedance (bool hi){ if (hi != outHi) { outHi = hi; configure(); } }
void LevelLoc::setCrunch (double v)        { crT = std::pow (10.0, crunchDb (v) / 20.0); }
void LevelLoc::setDarkness (double v)      { darkHzT = darknessHz (v); }
void LevelLoc::setMix (double v)           { mixT = clampd (v, 0.0, 1.0); }
void LevelLoc::setOutput (double v)        { outT = std::pow (10.0, outputDb (v) / 20.0); }
void LevelLoc::setFastRelease (bool f)
{
    fast = f;
    const double s = f ? kFastScale : 1.0;
    relK   = 1.0 - std::exp (-1.0 / ((f ? kRelFast : kRelSlow) * fs4));
    memUpK = 1.0 - std::exp (-1.0 / (kMemUp * s * fs4));
    memDnK = 1.0 - std::exp (-1.0 / (kMemDn * s * fs4));
}

double LevelLoc::grDb() const
{
    const double g = ch[0].lastGain > ch[1].lastGain ? ch[1].lastGain : ch[0].lastGain;
    return g > 1e-9 ? clampd (-20.0 * std::log10 (g), 0.0, 80.0) : 80.0;
}

//==============================================================================
// One oversampled sample of one side's signal path. Returns the amplifier output
// (for the detector); the finished wet signal goes to wetOut.
inline double LevelLoc::tickSignal (Channel& c, double x, double& wetOut)
{
    // T1 and the INPUT LEVEL pot
    const double vs = c.inXfmr.tick (x * inStep) * inG;

    // Q9 gain cell: Rs into the FET channel to AC ground. Channel current
    //   i = g vd + A vd^2 (the drain swing modulating Vds with no gate feedback)
    // solved with Rs: (vs - vd) / Rs = g vd + A vd^2
    const double ov = kNVt * softplus ((vc - kVcOn) / kNVt);
    const double g = 2.0 * kBeta * ov;
    const double Gs = 1.0 / rs;
    const double A = -kFetDist * g / (2.0 * (ov + kVMin));
    const double B = g + Gs;
    const double cc = vs * Gs;
    double disc = B * B + 4.0 * A * cc;
    if (disc < 0.0) disc = 0.0;
    const double vd = 2.0 * cc / (B + std::sqrt (disc));
    c.lastGain = Gs / B;

    // Q1 / Q2 amplifier
    double amp = transistor (kAmpGain * vd, kRailPos, kRailNeg, kAmpKnee, kAmpH2);
    amp = c.ampHp.tick (c.ampLp.tick (amp));

    // Detector input from the DISTANCE SELECTOR tap, full-wave rectified
    double sc = kScGain * tap * c.scLp.tick (c.scHp.tick (amp));
    sc = railClip (sc, kScRail);
    const double r = std::fabs (sc) - kVbe;
    c.rect = r > 0.0 ? r : 0.0;

    // CRUNCH: make-up drive into the output stage, output transformer, DARKNESS
    double y = transistor (crG * amp, kOutRail, kOutRail * 0.9, kOutKnee, kOutH2);
    y = c.outDc.tick (y);
    y = c.outXfmr.tick (y * outStep);
    y = c.dark.tick (y);
    wetOut = y * kOutScale;
    return amp;
}

void LevelLoc::process (const float* inL, const float* inR, float* outL, float* outR, int n, bool stereo)
{
    const double toV = kVoltsPerUnit;
    const int lat = latencySamples();
    if (stereo && ! wasStereo) ch[1] = ch[0];     // the right side picks up where the mono path is
    wasStereo = stereo;
    for (int i = 0; i < n; ++i)
    {
        inG += (inT - inG) * smK;
        crG += (crT - crG) * smK;
        mixG += (mixT - mixG) * smK;
        outG += (outT - outG) * smK;
        tap += (tapT - tap) * smK;
        inStep += (inStepT - inStep) * smK;
        outStep += (outStepT - outStep) * smK;
        if (darkHz != darkHzT)
        {
            darkHz += (darkHzT - darkHz) * smK;
            if (std::fabs (darkHzT - darkHz) < 0.5) darkHz = darkHzT;
            if (++darkCount >= 16 || darkHz == darkHzT)
            {
                darkCount = 0;
                const double f = clampd (darkHz, 20.0, 0.45 * fs4);
                ch[0].dark.lowpass (f, 0.7071, fs4);
                ch[1].dark.lowpass (f, 0.7071, fs4);
            }
        }

        const double xl = inL[i], xr = stereo ? inR[i] : inL[i];
        double ul[4], ur[4], yl[4], yr[4];
        ch[0].up.upsample (xl * toV, ul);
        if (stereo) ch[1].up.upsample (xr * toV, ur);

        for (int k = 0; k < 4; ++k)
        {
            tickSignal (ch[0], ul[k], yl[k]);
            double d = ch[0].rect;
            if (stereo)
            {
                tickSignal (ch[1], ur[k], yr[k]);
                if (ch[1].rect > d) d = ch[1].rect;
            }
            // 2u store: charged fast by the detector, relaxing through 1M towards the memory
            if (d > kVcMax) d = kVcMax;
            if (d > vc) vc += (d - vc) * atkK;
            const double floor = kMemShare * mem;
            if (vc > floor) vc -= (vc - floor) * relK;
            // memory follows the store up slowly and fades more slowly still
            if (vc > mem) mem += (vc - mem) * memUpK;
            else          mem -= mem * memDnK;
        }

        // Dry, delayed to line up with the oversampled path
        const double dl = dryLine[0][(dryPos + kDryLen - lat) % kDryLen];
        const double dr = dryLine[1][(dryPos + kDryLen - lat) % kDryLen];
        dryLine[0][dryPos] = xl;
        dryLine[1][dryPos] = xr;
        dryPos = (dryPos + 1) % kDryLen;

        const double wl = ch[0].down.downsample (yl);
        const double ol = (dl + (wl - dl) * mixG) * outG;
        outL[i] = (float) ol;
        if (stereo)
        {
            const double wr = ch[1].down.downsample (yr);
            outR[i] = (float) ((dr + (wr - dr) * mixG) * outG);
        }
        else
        {
            outR[i] = outL[i];
            ch[1].lastGain = ch[0].lastGain;
        }
    }
}

} // namespace tbll
