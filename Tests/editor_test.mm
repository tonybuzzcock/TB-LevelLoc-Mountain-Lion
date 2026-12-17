// editor_test.mm  (macOS only)
// Loads the built plugin, opens its panel in an offscreen window the way a host
// does, renders screenshots, drives the controls with synthetic mouse events,
// checks host automation messages, and closes it again.
//
//   editor_test <plugin binary> <output dir for PNGs>

#import <Cocoa/Cocoa.h>

#include "../Source/VST2/vst2_abi.h"
#include "../Source/VST2/Params.h"
#include "../Source/VST2/Editor.h"

#include <dlfcn.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <algorithm>
#include <vector>

static int failures = 0;
static void check (bool ok, const char* what)
{
    std::printf ("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (! ok) ++failures;
}

static int automateCalls = 0, beginCalls = 0, endCalls = 0;
static VstIntPtr VST_CALL hostCallback (AEffect*, VstInt32 opcode, VstInt32, VstIntPtr, void*, float)
{
    switch (opcode)
    {
        case audioMasterVersion:   return 2400;
        case audioMasterAutomate:  ++automateCalls; return 0;
        case audioMasterBeginEdit: ++beginCalls; return 1;
        case audioMasterEndEdit:   ++endCalls; return 1;
        default:                   return 0;
    }
}

typedef AEffect* (*EntryProc) (audioMasterCallback);

static VstIntPtr call (AEffect* e, VstInt32 op, VstInt32 idx = 0, VstIntPtr val = 0, void* ptr = 0, float opt = 0.0f)
{
    return e->dispatcher (e, op, idx, val, ptr, opt);
}

static NSData* renderPNG (NSView* v, const std::string& path)
{
    const NSRect b = [v bounds];
    NSBitmapImageRep* rep = [v bitmapImageRepForCachingDisplayInRect: b];
    [v cacheDisplayInRect: b toBitmapImageRep: rep];
    NSData* png = [rep representationUsingType: NSPNGFileType properties: [NSDictionary dictionary]];
    [png writeToFile: [NSString stringWithUTF8String: path.c_str()] atomically: YES];
    std::printf ("  wrote %s (%lu bytes)\n", path.c_str(), (unsigned long) [png length]);
    return png;
}

// Send a mouse event at a point in the panel's (flipped) coordinates.
static void mouse (NSWindow* w, NSView* v, NSEventType type, NSPoint panelPt, int clicks = 1, NSUInteger mods = 0)
{
    const NSPoint wp = [v convertPoint: panelPt toView: nil];
    NSEvent* e = [NSEvent mouseEventWithType: type location: wp modifierFlags: mods timestamp: 0
                                windowNumber: [w windowNumber] context: nil eventNumber: 0
                                  clickCount: clicks pressure: 1.0f];
    if (type == NSLeftMouseDown) [v mouseDown: e];
    else if (type == NSLeftMouseDragged) [v mouseDragged: e];
    else [v mouseUp: e];
}

static void pump (double secs)
{
    [[NSRunLoop currentRunLoop] runUntilDate: [NSDate dateWithTimeIntervalSinceNow: secs]];
}

static void click (NSWindow* w, NSView* v, CGFloat x, CGFloat y, NSUInteger mods = 0)
{
    mouse (w, v, NSLeftMouseDown, NSMakePoint (x, y), 1, mods);
    mouse (w, v, NSLeftMouseUp,   NSMakePoint (x, y), 1, mods);
}

// Play a block through the plugin (stereo)
static void play (AEffect* e, double amp, double hz, int n)
{
    std::vector<float> a (n), b (n), oa (n), ob (n);
    for (int i = 0; i < n; ++i) a[i] = b[i] = (float) (amp * std::sin (2.0 * 3.14159265358979 * hz * i / 44100.0));
    float* in[2] = { &a[0], &b[0] };
    float* out[2] = { &oa[0], &ob[0] };
    for (int i = 0; i < n; i += 512)
    {
        float* ii[2] = { in[0] + i, in[1] + i };
        float* oo[2] = { out[0] + i, out[1] + i };
        e->processReplacing (e, ii, oo, std::min (512, n - i));
    }
}

int main (int argc, char** argv)
{
    if (argc < 3) { std::printf ("usage: %s <plugin binary> <png dir>\n", argv[0]); return 2; }
    setvbuf (stdout, 0, _IONBF, 0);   // unbuffered, so a crash still shows how far it got
    NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];
    [NSApplication sharedApplication];
    const std::string dir = argv[2];

    // Keep the test's presets away from any real ones
    const std::string presetFile = dir + "/test_presets/Presets.txt";
    setenv ("TBLL_PRESET_FILE", presetFile.c_str(), 1);
    std::remove (presetFile.c_str());

    void* lib = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
    if (! lib) { std::printf ("dlopen failed: %s\n", dlerror()); return 1; }
    EntryProc entry = (EntryProc) dlsym (lib, "VSTPluginMain");
    if (! entry) { std::printf ("no entry point\n"); return 1; }
    AEffect* e = entry (hostCallback);
    call (e, effOpen);
    call (e, effSetSampleRate, 0, 0, 0, 44100.0f);
    call (e, effMainsChanged, 0, 1);

    using namespace tbll;
    std::printf ("Editor\n");
    check ((e->flags & effFlagsHasEditor) != 0, "plugin reports a custom editor");
    ERect* r = 0;
    call (e, effEditGetRect, 0, 0, &r);
    check (r && r->right - r->left == kEditorWidth && r->bottom - r->top == kEditorHeight,
           "editor size as declared");

    NSWindow* win = [[NSWindow alloc] initWithContentRect: NSMakeRect (0, 0, kEditorWidth, kEditorHeight)
                                                styleMask: NSBorderlessWindowMask
                                                  backing: NSBackingStoreBuffered defer: NO];
    NSView* parent = [win contentView];
    check (call (e, effEditOpen, 0, 0, parent) == 1, "effEditOpen succeeds");
    check ([[parent subviews] count] == 1, "panel view added to the host's view");
    NSView* panel = [[parent subviews] count] ? [[parent subviews] objectAtIndex: 0] : nil;
    if (! panel) return 1;
    check (NSEqualSizes ([panel frame].size, NSMakeSize (kEditorWidth, kEditorHeight)), "panel has the declared size");

    NSData* pngDefault = renderPNG (panel, dir + "/panel_default.png");
    check ([pngDefault length] > 10000, "panel renders");

    std::printf ("\nControls\n");
    // Drag the INPUT LEVEL knob down 50 px: -0.25
    e->setParameter (e, kInputLevel, 0.5f);
    const float g0 = e->getParameter (e, kInputLevel);
    automateCalls = beginCalls = endCalls = 0;
    mouse (win, panel, NSLeftMouseDown,    NSMakePoint (192, 124));
    mouse (win, panel, NSLeftMouseDragged, NSMakePoint (192, 149));
    mouse (win, panel, NSLeftMouseDragged, NSMakePoint (192, 174));
    mouse (win, panel, NSLeftMouseUp,      NSMakePoint (192, 174));
    const float g1 = e->getParameter (e, kInputLevel);
    std::printf ("  Input Level %.2f -> %.2f\n", g0, g1);
    check (std::fabs (g1 - (g0 - 0.25f)) < 0.02f, "dragging a knob down turns it down");
    check (automateCalls > 0 && beginCalls == 1 && endCalls == 1, "host gets begin / automate / end");

    mouse (win, panel, NSLeftMouseDown, NSMakePoint (192, 124), 2);
    mouse (win, panel, NSLeftMouseUp,   NSMakePoint (192, 124), 2);
    check (std::fabs (e->getParameter (e, kInputLevel) - kDefaults[kInputLevel]) < 1e-6f, "double-click resets a knob");

    // Each knob answers where it is drawn
    {
        const int knobs[5] = { kInputLevel, kCrunch, kDarkness, kMix, kOutput };
        const CGFloat kx[5] = { 192, 320, 416, 512, 608 };
        const CGFloat ky[5] = { 124, 328, 328, 328, 328 };
        bool all = true;
        for (int k = 0; k < 5; ++k)
        {
            for (int j = 0; j < 5; ++j) e->setParameter (e, knobs[j], 0.5f);
            mouse (win, panel, NSLeftMouseDown,    NSMakePoint (kx[k], ky[k]));
            mouse (win, panel, NSLeftMouseDragged, NSMakePoint (kx[k], ky[k] - 20));
            mouse (win, panel, NSLeftMouseUp,      NSMakePoint (kx[k], ky[k] - 20));
            bool others = true;
            for (int j = 0; j < 5; ++j) if (j != k && e->getParameter (e, knobs[j]) != 0.5f) others = false;
            if (! (e->getParameter (e, knobs[k]) > 0.55f) || ! others) { all = false; std::printf ("  knob %d did not turn alone\n", knobs[k]); }
        }
        for (int j = 0; j < 5; ++j) e->setParameter (e, knobs[j], kDefaults[knobs[j]]);
        check (all, "INPUT LEVEL, CRUNCH, DARKNESS, MIX, OUTPUT each turn on their own");
    }

    // DISTANCE SELECTOR: click each slide position, then each legend
    {
        const CGFloat sx[3] = { 590, 612, 634 }, lx[3] = { 552, 612, 676 };
        bool ok = true;
        for (int k = 2; k >= 0; --k)
        {
            click (win, panel, sx[k], 184);
            if (stepIndex (e->getParameter (e, kDistanceSel), kDistCount) != k) ok = false;
        }
        check (ok, "DISTANCE slide moves to the clicked position");
        ok = true;
        for (int k = 0; k < 3; ++k)
        {
            click (win, panel, lx[k], 218);
            if (stepIndex (e->getParameter (e, kDistanceSel), kDistCount) != k) ok = false;
        }
        check (ok, "clicking a legend (6\" / 12\" / 18\") selects it");
        pump (0.1);
        renderPNG (panel, dir + "/panel_distance_18.png");
        e->setParameter (e, kDistanceSel, kDefaults[kDistanceSel]);
    }

    // Strip rockers: top half = top legend, bottom half = bottom legend
    {
        const int ps[3] = { kInImp, kOutImp, kReleaseSw };
        const CGFloat xs[3] = { 60, 132, 222 };
        bool ok = true;
        for (int k = 0; k < 3; ++k)
        {
            click (win, panel, xs[k], 322);
            if (! isOn (e->getParameter (e, ps[k]))) ok = false;
            click (win, panel, xs[k], 342);
            if (isOn (e->getParameter (e, ps[k]))) ok = false;
        }
        check (ok, "INPUT / OUTPUT IMPEDANCE and RELEASE rockers switch both ways");
        click (win, panel, 222, 322);
        pump (0.1);
        renderPNG (panel, dir + "/panel_release_fast.png");
        click (win, panel, 222, 342);
    }

    // POWER toggle
    {
        click (win, panel, 912, 170);
        check (! isOn (e->getParameter (e, kPower)), "POWER toggle switches off");
        pump (0.1);
        renderPNG (panel, dir + "/panel_power_off.png");
        click (win, panel, 912, 170);
        check (isOn (e->getParameter (e, kPower)), "and on again");
    }

    // MASTER CONTROL = BYPASS: this plugin only. Fades to the dry input, then passes it bit for bit (delayed by the latency).
    {
        click (win, panel, 1050, 146);
        check (e->getParameter (e, kBypass) >= 0.5f, "MASTER CONTROL down: BYPASS");
        const int n = 22050, lat = e->initialDelay;
        std::vector<float> a (n), b (n), oa (n), ob (n);
        for (int i = 0; i < n; ++i) { a[i] = (float) (0.3 * std::sin (0.031 * i)); b[i] = (float) (0.2 * std::sin (0.017 * i)); }
        float* in[2] = { &a[0], &b[0] };
        float* out[2] = { &oa[0], &ob[0] };
        e->processReplacing (e, in, out, n);
        bool exact = true;
        for (int i = n / 2; i < n; ++i) if (oa[i] != a[i - lat] || ob[i] != b[i - lat]) exact = false;
        check (exact, "bypassed: the input comes out bit for bit");
        pump (0.1);
        renderPNG (panel, dir + "/panel_bypassed.png");
        click (win, panel, 1050, 112);
        check (e->getParameter (e, kBypass) < 0.5f, "MASTER CONTROL up: LEVEL-LOC");
    }

    // DARKNESS turned shows in the readout
    mouse (win, panel, NSLeftMouseDown,    NSMakePoint (416, 328));
    mouse (win, panel, NSLeftMouseDragged, NSMakePoint (416, 238));
    mouse (win, panel, NSLeftMouseUp,      NSMakePoint (416, 238));
    renderPNG (panel, dir + "/panel_readout.png");
    e->setParameter (e, kDarkness, kDefaults[kDarkness]);

    std::printf ("\nPresets\n");
    #define SLOT(k) NSMakePoint (728.0 + (k) * 27.0 + 12.0, 332.0)
    e->setParameter (e, kInputLevel, 0.3f);
    e->setParameter (e, kDistanceSel, 1.0f);
    pump (0.1);
    mouse (win, panel, NSLeftMouseDown, NSMakePoint (693, 332));    // SAVE
    mouse (win, panel, NSLeftMouseUp,   NSMakePoint (693, 332));
    mouse (win, panel, NSLeftMouseDown, SLOT (2));                   // slot 3
    mouse (win, panel, NSLeftMouseUp,   SLOT (2));
    FILE* pf = std::fopen (presetFile.c_str(), "r");
    check (pf != 0, "SAVE then a slot writes the preset file");
    if (pf) std::fclose (pf);

    // Saving opens a name box over the readout
    NSTextField* field = nil;
    for (NSView* sv in [panel subviews])
        if ([sv isKindOfClass: [NSTextField class]]) field = (NSTextField*) sv;
    check (field != nil, "saving opens a box to name the preset");
    renderPNG (panel, dir + "/panel_naming.png");
    if (field)
    {
        [field setStringValue: @"Drum room smash, 18 in, crunch on 7, dark"];
        [field sendAction: [field action] to: [field target]];       // Return
        pump (0.2);
    }
    bool named = false;
    pf = std::fopen (presetFile.c_str(), "r");
    if (pf)
    {
        char ln[256];
        while (std::fgets (ln, sizeof (ln), pf)) if (std::strstr (ln, "name 3: Drum room smash, 18 in, crunch on 7, dark")) named = true;
        std::fclose (pf);
    }
    check (named, "Return saves the name with the preset");
    bool gone = true;
    for (NSView* sv in [panel subviews]) if ([sv isKindOfClass: [NSTextField class]]) gone = false;
    check (gone, "and the name box goes away");
    renderPNG (panel, dir + "/panel_preset_saved.png");

    e->setParameter (e, kInputLevel, 0.9f);
    e->setParameter (e, kDistanceSel, 0.0f);
    e->setParameter (e, kBypass, 1.0f);
    pump (0.1);
    automateCalls = 0;
    mouse (win, panel, NSLeftMouseDown, SLOT (2));
    mouse (win, panel, NSLeftMouseUp,   SLOT (2));
    check (std::fabs (e->getParameter (e, kInputLevel) - 0.3f) < 1e-5f
           && stepIndex (e->getParameter (e, kDistanceSel), kDistCount) == 2, "clicking the slot recalls the saved settings");
    check (e->getParameter (e, kBypass) >= 0.5f, "recalling a preset leaves BYPASS alone");
    e->setParameter (e, kBypass, 0.0f);
    check (automateCalls >= kNumParams - 1, "recall tells the host about every parameter");
    renderPNG (panel, dir + "/panel_preset_loaded.png");

    // Clicking the readout while the preset is in use renames it; Esc keeps the old name
    mouse (win, panel, NSLeftMouseDown, NSMakePoint (1069, 332));
    mouse (win, panel, NSLeftMouseUp,   NSMakePoint (1069, 332));
    field = nil;
    for (NSView* sv in [panel subviews]) if ([sv isKindOfClass: [NSTextField class]]) field = (NSTextField*) sv;
    check (field != nil && [[field stringValue] isEqualToString: @"Drum room smash, 18 in, crunch on 7, dark"], "clicking the readout opens the name to edit");
    if (field)
    {
        [field setStringValue: @"Something else"];
        [(id) panel control: field textView: nil doCommandBySelector: @selector (cancelOperation:)];   // Esc
        pump (0.2);
    }
    named = false;
    pf = std::fopen (presetFile.c_str(), "r");
    if (pf)
    {
        char ln[256];
        while (std::fgets (ln, sizeof (ln), pf)) if (std::strstr (ln, "name 3: Drum room smash, 18 in, crunch on 7, dark")) named = true;
        std::fclose (pf);
    }
    check (named, "Esc keeps the old name");

    const float before = e->getParameter (e, kInputLevel);
    mouse (win, panel, NSLeftMouseDown, SLOT (5));                   // empty slot 6
    mouse (win, panel, NSLeftMouseUp,   SLOT (5));
    check (e->getParameter (e, kInputLevel) == before, "an empty slot changes nothing");
    e->setParameter (e, kDistanceSel, kDefaults[kDistanceSel]);
    e->setParameter (e, kInputLevel, kDefaults[kInputLevel]);

    std::printf ("\nHost automation shows on the panel\n");
    NSData* pngBefore = renderPNG (panel, dir + "/panel_before_host.png");
    e->setParameter (e, kCrunch, 1.0f);
    e->setParameter (e, kDistanceSel, 0.0f);
    pump (0.3);
    NSData* pngAfter = renderPNG (panel, dir + "/panel_changed.png");
    check (! [pngAfter isEqualToData: pngBefore], "panel redraws after host changes");

    std::printf ("\nShowcase\n");
    {
        for (int i = 0; i < kNumParams; ++i) e->setParameter (e, i, kDefaults[i]);
        e->setParameter (e, kInputLevel, 0.65f);
        e->setParameter (e, kCrunch, 0.55f);
        e->setParameter (e, kDarkness, 0.3f);
        e->setParameter (e, kMix, 0.8f);
        play (e, 0.3, 1000.0, 44100);
        pump (0.3);
        click (win, panel, 192, 124);                                 // readout shows INPUT LEVEL
        renderPNG (panel, dir + "/panel_showcase.png");
        check (true, "showcase rendered");
    }
    std::printf ("\nClose\n");
    call (e, effEditClose);
    check ([[parent subviews] count] == 0, "effEditClose removes the panel");
    check (call (e, effEditOpen, 0, 0, parent) == 1 && [[parent subviews] count] == 1, "reopens");
    call (e, effEditClose);
    call (e, effMainsChanged, 0, 0);
    call (e, effClose);
    [win release];
    [pool release];      // drain before unloading the plugin's code
    dlclose (lib);

    std::printf ("\n%s (%d failure%s)\n", failures ? "FAILED" : "ALL EDITOR CHECKS PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
