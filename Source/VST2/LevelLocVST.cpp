// LevelLocVST.cpp
// VST 2.4 wrapper for TB Level-Loc (Shure Level-Loc M62 Audio Level Controller, plus
// the Devil-Loc Deluxe extras).
//
// - Parameters follow the unit's front panel (INPUT LEVEL, DISTANCE SELECTOR, the power
//   toggle), then the plugin strip (INPUT / OUTPUT IMPEDANCE, CRUNCH, RELEASE, DARKNESS,
//   MIX, OUTPUT), then BYPASS (the MASTER CONTROL LEVEL-LOC / BYPASS switch).
// - Stereo in, stereo out: two signal paths with one shared (linked) control voltage.
//   A mono source (both inputs the same) runs one path and feeds both outputs.
// - BYPASS crossfades this plugin to its dry input over about 10 ms, the dry delayed by
//   the plugin's latency so the two line up; fully bypassed it passes the (delayed)
//   input bit for bit. It is not tied to the host's bypass, so PatchWork and the other
//   plugins in it are unaffected; presets leave it alone, and the host saves it with
//   the session. POWER off does the same (the unit with its battery switched off).
// - On the Mac, a custom panel (PanelView.mm); elsewhere the host shows generic
//   controls.
// - Latency: the 4x oversampler's, reported to the host.
// - Plain C++98; the editor uses only Cocoa APIs present in Mac OS X 10.8.5.

#include "vst2_abi.h"
#include "Params.h"
#include "Editor.h"
#include "Presets.h"
#include "../DSP/LevelLoc.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>

#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
  #include <xmmintrin.h>
  #define TBVS_HAVE_SSE 1
#endif

namespace
{

const VstInt32 kUniqueID    = VST_FOURCC ('T', 'B', 'l', 'l');
const VstInt32 kVersion     = 1000;       // 1.0.0
const VstInt32 kNumChannels = 2;
const char* const kPluginName = "TB Level-Loc";

using namespace tbll;

void copyString (char* dst, const char* src, size_t maxLen)
{
    std::strncpy (dst, src, maxLen);
    dst[maxLen] = 0;
}

class LevelLocVST : public EditorHost
{
public:
    explicit LevelLocVST (audioMasterCallback hostCallback)
        : host (hostCallback), sampleRate (44100.0), editor (0), byp (0.0f), bypK (0.01f), dryPos (0)
    {
        std::memset (&effect, 0, sizeof (effect));
        effect.magic = kEffectMagic;
        effect.dispatcher = &dispatcherProc;
        effect.process = &processAccumulateProc;
        effect.setParameter = &setParameterProc;
        effect.getParameter = &getParameterProc;
        effect.processReplacing = &processReplacingProc;
        effect.processDoubleReplacing = 0;
        effect.numPrograms = 1;
        effect.numParams = kNumParams;
        effect.numInputs = kNumChannels;
        effect.numOutputs = kNumChannels;
        effect.flags = effFlagsCanReplacing;
#if defined(__APPLE__)
        effect.flags |= effFlagsHasEditor;
#endif
        effect.initialDelay = LevelLoc::latencySamples();
        effect.ioRatio = 1.0f;
        effect.object = this;
        effect.uniqueID = kUniqueID;
        effect.version = kVersion;

        for (int i = 0; i < kNumParams; ++i)
            params[i] = kDefaults[i];

        copyString (programName, "Default", kVstMaxProgNameLen);
        applyAllParams();
        prepare();
    }

    ~LevelLocVST()
    {
#if defined(__APPLE__)
        if (editor) editorClose (editor);
#endif
    }

    AEffect* getAEffect() { return &effect; }

    //==========================================================================
    // EditorHost
    float getParam (int index) const
    {
        return (index >= 0 && index < kNumParams) ? params[index] : 0.0f;
    }
    void getParamDisplay (int index, char* text) const
    {
        if (index >= 0 && index < kNumParams) formatParam (index, text);
        else text[0] = 0;
    }
    float getMeter (int which) const
    {
        if (which == kMeterGrDb) return (float) unit.grDb();
        return 0.0f;
    }
    void guiBeginEdit (int index) { if (host) host (&effect, audioMasterBeginEdit, index, 0, 0, 0.0f); }
    void guiEndEdit (int index)   { if (host) host (&effect, audioMasterEndEdit, index, 0, 0, 0.0f); }
    void guiSetParam (int index, float value)
    {
        setParameter (index, value);
        if (host && index >= 0 && index < kNumParams)
            host (&effect, audioMasterAutomate, index, 0, 0, params[index]);
    }

    void refreshPresets() { presets.load(); }
    bool presetExists (int slot) const { return presets.has (slot); }
    bool savePreset (int slot)
    {
        presets.load();                 // keep slots saved by other instances
        presets.put (slot, params);
        return presets.save();
    }
    void presetName (int slot, char* text, int size) const
    {
        if (! text || size <= 0) return;
        const std::string n = presets.name (slot);
        std::strncpy (text, n.c_str(), (size_t) size - 1);
        text[size - 1] = 0;
    }
    bool renamePreset (int slot, const char* name)
    {
        presets.load();                 // keep slots saved by other instances
        if (! presets.has (slot)) return false;
        presets.setName (slot, name ? name : "");
        return presets.save();
    }
    bool loadPreset (int slot)
    {
        float v[kNumParams];
        if (! presets.get (slot, v)) return false;
        for (int i = 0; i < kNumParams; ++i)
        {
            if (i == kBypass) continue;     // a preset never bypasses the plugin
            guiBeginEdit (i);
            guiSetParam (i, v[i]);
            guiEndEdit (i);
        }
        return true;
    }

private:
    //==========================================================================
    static LevelLocVST* self (AEffect* e) { return static_cast<LevelLocVST*> (e->object); }

    static VstIntPtr VST_CALL dispatcherProc (AEffect* e, VstInt32 opcode, VstInt32 index,
                                              VstIntPtr value, void* ptr, float opt)
    {
        LevelLocVST* p = self (e);
        if (opcode == effClose)
        {
            delete p;
            return 1;
        }
        return p->dispatch (opcode, index, value, ptr, opt);
    }

    static void VST_CALL setParameterProc (AEffect* e, VstInt32 index, float value)
    {
        self (e)->setParameter (index, value);
    }

    static float VST_CALL getParameterProc (AEffect* e, VstInt32 index)
    {
        LevelLocVST* p = self (e);
        return (index >= 0 && index < kNumParams) ? p->params[index] : 0.0f;
    }

    static void VST_CALL processReplacingProc (AEffect* e, float** in, float** out, VstInt32 n)
    {
        self (e)->processReplacing (in, out, n);
    }

    static void VST_CALL processAccumulateProc (AEffect* e, float** in, float** out, VstInt32 n)
    {
        LevelLocVST* p = self (e);
        float* tmp[kNumChannels];
        for (int c = 0; c < kNumChannels; ++c)
            tmp[c] = p->scratch[c];

        VstInt32 done = 0;
        while (done < n)
        {
            const VstInt32 chunk = (n - done) < kScratch ? (n - done) : kScratch;
            float* ins[kNumChannels];
            for (int c = 0; c < kNumChannels; ++c)
                ins[c] = in[c] + done;
            p->processReplacing (ins, tmp, chunk);
            for (int c = 0; c < kNumChannels; ++c)
                for (VstInt32 i = 0; i < chunk; ++i)
                    out[c][done + i] += tmp[c][i];
            done += chunk;
        }
    }

    //==========================================================================
    VstIntPtr dispatch (VstInt32 opcode, VstInt32 index, VstIntPtr value, void* ptr, float opt)
    {
        switch (opcode)
        {
            case effOpen:              return 0;
            case effSetProgram:        return 0;
            case effGetProgram:        return 0;
            case effSetProgramName:
                if (ptr) copyString (programName, (const char*) ptr, kVstMaxProgNameLen);
                return 0;
            case effGetProgramName:
                if (ptr) copyString ((char*) ptr, programName, kVstMaxProgNameLen);
                return 0;
            case effGetProgramNameIndexed:
                if (ptr && index == 0) { copyString ((char*) ptr, programName, kVstMaxProgNameLen); return 1; }
                return 0;

            case effGetParamLabel:
                if (ptr && index >= 0 && index < kNumParams)
                    copyString ((char*) ptr, kParamKind[index] == kOutKind ? "dB" : (kParamKind[index] == kDarkKind ? "Hz" : (kParamKind[index] == kMixKind ? "%" : "")), kVstMaxParamStrLen);
                return 0;
            case effGetParamDisplay:
                if (ptr && index >= 0 && index < kNumParams)
                    formatParam (index, (char*) ptr);
                return 0;
            case effGetParamName:
                if (ptr && index >= 0 && index < kNumParams)
                    copyString ((char*) ptr, kParamNames[index], kVstMaxParamStrLen);
                return 0;
            case effCanBeAutomated:
                return (index >= 0 && index < kNumParams) ? 1 : 0;

            case effSetSampleRate:
                if (opt > 0.0f) sampleRate = opt;
                return 0;
            case effSetBlockSize:
                return 0;
            case effMainsChanged:
                if (value) prepare();
                return 0;

#if defined(__APPLE__)
            case effEditGetRect:
                if (ptr)
                {
                    editRect.top = 0; editRect.left = 0;
                    editRect.bottom = (short) kEditorHeight; editRect.right = (short) kEditorWidth;
                    *(ERect**) ptr = &editRect;
                    return 1;
                }
                return 0;
            case effEditOpen:
                if (editor) { editorClose (editor); editor = 0; }
                if (ptr) editor = editorOpen (ptr, this);
                return editor ? 1 : 0;
            case effEditClose:
                if (editor) { editorClose (editor); editor = 0; }
                return 0;
            case effEditIdle:
                return 0;
#endif
            case effGetPlugCategory:   return kPlugCategEffect;
            case effGetEffectName:
                if (ptr) copyString ((char*) ptr, kPluginName, kVstMaxEffectNameLen);
                return 1;
            case effGetProductString:
                if (ptr) copyString ((char*) ptr, kPluginName, kVstMaxProductStrLen);
                return 1;
            case effGetVendorString:
                if (ptr) copyString ((char*) ptr, "TB", kVstMaxVendorStrLen);
                return 1;
            case effGetVendorVersion:  return kVersion;
            case effGetVstVersion:     return 2400;

            case effCanDo:
                if (ptr)
                {
                    const char* s = (const char*) ptr;
                    if (! std::strcmp (s, "plugAsChannelInsert") || ! std::strcmp (s, "plugAsSend"))
                        return 1;
                    if (! std::strcmp (s, "receiveVstEvents") || ! std::strcmp (s, "receiveVstMidiEvent")
                        || ! std::strcmp (s, "sendVstEvents") || ! std::strcmp (s, "sendVstMidiEvent"))
                        return -1;
                }
                return 0;

            case effGetTailSize:       return (VstIntPtr) (LevelLoc::latencySamples() + sampleRate * 0.05);
            case effStartProcess:      return 0;
            case effStopProcess:       return 0;
            default:                   return 0;
        }
    }

    void formatParam (int index, char* text) const
    {
        char buf[32];
        const float v = params[index];
        switch (kParamKind[index])
        {
            case kDial:     std::snprintf (buf, sizeof (buf), "%.1f", 10.0 * v); break;
            case kDistKind:
            {
                static const char* const names[kDistCount] = { "6 in", "12 in", "18 in" };
                std::strcpy (buf, names[stepIndex (v, kDistCount)]);
                break;
            }
            case kOnOff:    std::strcpy (buf, isOn (v) ? "On" : "Off"); break;
            case kImpKind:  std::strcpy (buf, isOn (v) ? "Hi" : "Lo"); break;
            case kRelKind:  std::strcpy (buf, isOn (v) ? "Fast" : "Slow"); break;
            case kDarkKind:
            {
                const double hz = LevelLoc::darknessHz (v);
                if (v <= 0.0f) std::strcpy (buf, "Open");
                else if (hz >= 1000.0) std::snprintf (buf, sizeof (buf), "%.1fk", hz / 1000.0);
                else std::snprintf (buf, sizeof (buf), "%.0f", hz);
                break;
            }
            case kMixKind:  std::snprintf (buf, sizeof (buf), "%.0f", 100.0 * v); break;
            case kOutKind:
            {
                double d = LevelLoc::outputDb (v);
                if (std::fabs (d) < 0.05) d = 0.0;
                std::snprintf (buf, sizeof (buf), "%+.1f", d);
                break;
            }
            case kBypassSw: std::strcpy (buf, isOn (v) ? "Bypass" : "In"); break;
            default:        buf[0] = 0; break;
        }
        copyString (text, buf, kVstMaxParamStrLen);
    }

    void setParameter (VstInt32 index, float value)
    {
        if (index < 0 || index >= kNumParams) return;
        if (! (value == value)) return;   // NaN guard
        if (value < 0.0f) value = 0.0f;
        if (value > 1.0f) value = 1.0f;
        params[index] = value;
        applyParam (index);
    }

    void applyParam (int index)
    {
        const double v = params[index];
        switch (index)
        {
            case kInputLevel:  unit.setInputLevel (v); break;
            case kDistanceSel: unit.setDistance (stepIndex (params[index], kDistCount)); break;
            case kInImp:       unit.setInputImpedance (isOn (params[index])); break;
            case kOutImp:      unit.setOutputImpedance (isOn (params[index])); break;
            case kCrunch:      unit.setCrunch (v); break;
            case kReleaseSw:   unit.setFastRelease (isOn (params[index])); break;
            case kDarkness:    unit.setDarkness (v); break;
            case kMix:         unit.setMix (v); break;
            case kOutput:      unit.setOutput (v); break;
            default: break;     // POWER and BYPASS are applied in processReplacing
        }
    }

    void applyAllParams()
    {
        for (int i = 0; i < kNumParams; ++i)
            applyParam (i);
    }

    void prepare()
    {
        unit.prepare (sampleRate);
        bypK = (float) (1.0 - std::exp (-1.0 / (0.003 * sampleRate)));   // about 10 ms to settle
        byp = dryWanted() ? 1.0f : 0.0f;
        std::memset (dryLine, 0, sizeof (dryLine));
        dryPos = 0;
    }

    // BYPASS: fade one side's output to its dry input; fully bypassed, the input bit for bit.
    // Returns the crossfade state at the end so both sides can follow the same curve.
    float applyBypass (float* out, const float* dry, VstInt32 n, float start, float target) const
    {
        float b = start;
        for (VstInt32 i = 0; i < n; ++i)
        {
            b += (target - b) * bypK;
            if (std::fabs (target - b) < 1e-5f) b = target;
            if (b >= 1.0f) out[i] = dry[i];
            else           out[i] += (dry[i] - out[i]) * b;
        }
        return b;
    }

    bool dryWanted() const { return isOn (params[kBypass]) || ! isOn (params[kPower]); }

    void processReplacing (float** in, float** out, VstInt32 n)
    {
        if (n <= 0 || ! in || ! out) return;

#if TBVS_HAVE_SSE
        const unsigned int oldCsr = _mm_getcsr();
        _mm_setcsr (oldCsr | 0x8040);   // flush denormals to zero
#endif
        const int lat = LevelLoc::latencySamples();
        // Inputs may alias the outputs (in-place): process in chunks through scratch
        VstInt32 done = 0;
        while (done < n)
        {
            const VstInt32 chunk = (n - done) < kScratch ? (n - done) : kScratch;
            std::memcpy (inBuf[0], in[0] + done, (size_t) chunk * sizeof (float));
            std::memcpy (inBuf[1], in[1] + done, (size_t) chunk * sizeof (float));
            const bool stereo = std::memcmp (inBuf[0], inBuf[1], (size_t) chunk * sizeof (float)) != 0;
            unit.process (inBuf[0], inBuf[1], out[0] + done, out[1] + done, (int) chunk, stereo);

            // Dry signal delayed by the latency, so BYPASS lines up with the processed sound
            for (VstInt32 i = 0; i < chunk; ++i)
                for (int c = 0; c < kNumChannels; ++c)
                {
                    float* line = dryLine[c];
                    const float x = inBuf[c][i];
                    inBuf[c][i] = line[(dryPos + kDryLen - lat) % kDryLen];
                    line[dryPos] = x;
                    if (c == kNumChannels - 1) dryPos = (dryPos + 1) % kDryLen;
                }

            const float target = dryWanted() ? 1.0f : 0.0f;
            if (target != byp || byp != 0.0f)
            {
                const float start = byp;
                byp = applyBypass (out[0] + done, inBuf[0], chunk, start, target);
                if (out[1] != out[0]) applyBypass (out[1] + done, inBuf[1], chunk, start, target);
            }
            done += chunk;
        }

#if TBVS_HAVE_SSE
        _mm_setcsr (oldCsr);
#endif
    }

    //==========================================================================
    enum { kScratch = 512 };

    AEffect effect;
    audioMasterCallback host;
    double sampleRate;
    float params[kNumParams];
    char programName[kVstMaxProgNameLen + 1];
    LevelLoc unit;
    void* editor;
    ERect editRect;
    PresetStore presets;
    float scratch[kNumChannels][kScratch];   // processAccumulate's outputs
    float inBuf[kNumChannels][kScratch];     // processReplacing's inputs (in-place safe)
    float byp, bypK;                         // BYPASS crossfade (1 = dry)
    enum { kDryLen = 64 };                   // > the latency
    float dryLine[kNumChannels][kDryLen];
    int dryPos;
};

} // namespace

//==============================================================================
VST_EXPORT AEffect* VSTPluginMain (audioMasterCallback host)
{
    if (! host)
        return 0;
    LevelLocVST* plugin = new LevelLocVST (host);
    return plugin->getAEffect();
}

#if defined(__APPLE__)
VST_EXPORT AEffect* main_macho (audioMasterCallback host)
{
    return VSTPluginMain (host);
}
#endif
