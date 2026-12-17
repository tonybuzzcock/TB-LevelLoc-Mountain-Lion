// LevelLoc.h
// Shure Level-Loc (Model M62 Audio Level Controller), built from the user's schematic,
// plus the four extras of the Soundtoys Devil-Loc Deluxe (Crunch, Release fast / slow,
// Darkness, Mix).
//
// Signal path (everything at 4x the host rate):
//
//   INPUT transformer T1 (S1 INPUT IMPEDANCE LO / HI)
//   -> R1 50K INPUT LEVEL pot (+ 33K): the source resistance of the gain cell
//   -> Q9 JFET from the signal to AC ground (its source sits on the 10u bypass cap):
//      a voltage divider whose lower leg is the FET's channel. Nothing feeds the drain
//      signal back to the gate, so the FET's even-order distortion is all there: the
//      Level-Loc's grit.
//   -> Q1 / Q2 direct-coupled amplifier (2.7M / 1M + 680p feedback) on the 9 V
//      battery rail, which clips (asymmetrically) on transients the detector hasn't
//      caught yet
//   -> point E -> MASTER CONTROL S3 -> OUTPUT transformer T2 (S2 OUTPUT IMPEDANCE)
//
//   Detector, fed back from the amplifier output (so it is a leveller: the output
//   stays near one level however hard the input is pushed):
//   E -> 3.3K -> DISTANCE SELECTOR divider (18" or more: full, 12": -3.5 dB,
//   6" or less: -9.5 dB; 12K / 22K / 5.6K) -> D -> Q3, Q4 gain stages -> Q5 phase
//   splitter -> Q6 / Q7 full-wave peak detector charging the 2u store through 39 R
//   (fast attack) -> 1M discharge (about 2 s release) -> point C -> 1M -> the FET gate.
//
//   Program-dependent release: the store's charge also builds a slow "memory" (the
//   10u source capacitor / gate junction, modelled behaviourally) so that after long,
//   heavy limiting the release stretches out to many seconds (Soundtoys quote up to
//   22 s for the original); short hits recover in about 2 s.
//
// Devil-Loc Deluxe extras (after the detector tap, so they never change the levelling):
//   CRUNCH    make-up drive into the Q2 / output stage's transistor clipping (0 .. +30 dB)
//   RELEASE   SLOW (the circuit as drawn) or FAST
//   DARKNESS  12 dB/octave high cut after the distortion (open .. 800 Hz)
//   MIX       dry (delay-matched) .. wet
//   OUTPUT    plugin trim, +-12 dB
//
// Stereo: two signal paths sharing one control voltage (linked), so the image holds.
// Volts in and out internally, double precision, plain C++98, no allocation after
// construction.

#ifndef TBLL_LEVELLOC_H
#define TBLL_LEVELLOC_H

#include "Filters.h"
#include "Oversampler4x.h"

namespace tbll
{

enum Distance { kDist6 = 0, kDist12, kDist18, kNumDistances };

// A transformer: coupling high-pass, low-frequency core saturation, high-frequency roll-off.
struct Transformer
{
    FirstOrder hp, lp;
    double phi, leak, phiScale, satK, satV2;

    Transformer() : phi (0.0), leak (1.0), phiScale (0.0), satK (0.0), satV2 (1.0) {}
    void reset() { hp.reset(); lp.reset(); phi = 0.0; }
    void setup (double hpHz, double lpHz, double satVolts, double satAmount, double fs);
    inline double tick (double x)
    {
        phi = phi * leak + x * phiScale;
        const double y = x - satK * phi * phi * phi / satV2;
        return lp.tick (hp.tick (y));
    }
};

struct Channel
{
    Transformer inXfmr, outXfmr;
    FirstOrder ampLp, ampHp, scHp, scLp, outDc;
    Biquad dark;
    double lastGain;       // FET divider gain (for the meter)
    double rect;           // detector output this sample
    Oversampler4x up, down;
    void reset();
};

class LevelLoc
{
public:
    LevelLoc();

    void prepare (double sampleRate);
    void reset();

    // Front panel
    void setInputLevel (double v);      // INPUT LEVEL, 0..1 (0 .. 10 on the dial)
    void setDistance (int d);           // DISTANCE SELECTOR
    // Plugin strip
    void setInputImpedance (bool hi);   // S1
    void setOutputImpedance (bool hi);  // S2
    void setCrunch (double v);          // 0..1
    void setFastRelease (bool fast);
    void setDarkness (double v);        // 0..1
    void setMix (double v);             // 0 = dry .. 1 = wet
    void setOutput (double v);          // 0..1, 0.5 = 0 dB

    void process (const float* inL, const float* inR, float* outL, float* outR, int n, bool stereo = true);

    static int latencySamples() { return Oversampler4x::latencySamples(); }

    // Introspection
    static double inputLevelGain (double v);     // the pot (audio taper)
    static double crunchDb (double v);
    static double darknessHz (double v);
    static double outputDb (double v);
    double grDb() const;                         // gain reduction now (dB, >= 0)
    double controlVolts() const { return vc; }

    static const double kVoltsPerUnit;           // 1.0 in the host = this many volts peak

private:
    inline double tickSignal (Channel& c, double x, double& wetOut);
    void configure();

    double fs, fs4;
    int distance;
    bool inHi, outHi, fast;

    // smoothed controls
    double inT, inG, crT, crG, mixT, mixG, outT, outG, darkHzT, darkHz, smK;
    int darkCount;

    // detector
    double vc, mem;
    double atkK, relK, memUpK, memDnK;
    double tap, inStep, outStep, rs;
    double tapT, inStepT, outStepT;     // switch targets (the switches glide over ~20 ms)

    Channel ch[2];
    enum { kDryLen = 64 };
    double dryLine[2][kDryLen];
    int dryPos;
    bool wasStereo;
};

} // namespace tbll

#endif
