#include "MultiPAFixup.hpp"

#define super IOService
OSDefineMetaClassAndStructors(MultiPAFixup, IOService)

static const char *kTagBoot = "boot";
static const char *kTagWake = "wake";

// Register values the Windows driver leaves set on this laptop, in the order Windows writes them
// (register 0x05 = SHUTDOWN bit, written last). Multi-byte values are big-endian on the wire.
//   group 0 = core settings (v1.0 behaviour)
//   group 1 = speaker EQ: three biquads per channel, 20-byte blocks b0,b1,b2,a1,a2 (RT9119 datasheet, 0x20..0x2B
//             = CH1 BQ1..12, 0x40.. = CH2). Windows uses a 100 Hz high-pass plus two small dips (~700 Hz, ~8 kHz).
//   group 2 = extras Windows also writes: 0xD8 (de-pop circuit) and 0xD9 (under-voltage protection options)
struct Item { UInt8 reg; UInt8 len; UInt8 group; UInt8 data[20]; };
#define BQ(r, b0, b1, b2, a1, a2) { r, 20, 1, { \
    (UInt8)((b0)>>24),(UInt8)((b0)>>16),(UInt8)((b0)>>8),(UInt8)(b0), \
    (UInt8)((b1)>>24),(UInt8)((b1)>>16),(UInt8)((b1)>>8),(UInt8)(b1), \
    (UInt8)((b2)>>24),(UInt8)((b2)>>16),(UInt8)((b2)>>8),(UInt8)(b2), \
    (UInt8)((a1)>>24),(UInt8)((a1)>>16),(UInt8)((a1)>>8),(UInt8)(a1), \
    (UInt8)((a2)>>24),(UInt8)((a2)>>16),(UInt8)((a2)>>8),(UInt8)(a2) } }
static const Item kItems[] = {
    { 0x02, 1, 0, { 0x06 } },          // I2S format: 24-bit I2S
    { 0x06, 1, 0, { 0x08 } },          // over-current fault: latch
    { 0x07, 2, 0, { 0x02, 0x00 } },    // master volume 0x0200 (= -8 dB)
    { 0x0e, 1, 0, { 0x01 } },          // class-D output gain 3.5x
    { 0x10, 1, 0, { 0x21 } },          // DC protection enabled
    { 0xd8, 1, 2, { 0x01 } },          // de-pop circuit off (as Windows / Richtek init sequence)
    { 0xd9, 1, 2, { 0x00 } },          // UVP options as Windows
    { 0x18, 1, 0, { 0x18 } },          // EQ L/R link on
    BQ(0x20, 0x007ed20d, 0x03025be5, 0x007ed20d, 0x00fda153, 0x0382591d),
    BQ(0x21, 0x007ec228, 0x03069449, 0x007b9161, 0x00f96bb7, 0x0385ac76),
    BQ(0x22, 0x00782258, 0x03a69926, 0x00520011, 0x005966da, 0x03b5dd96),
    BQ(0x40, 0x007ed20d, 0x03025be5, 0x007ed20d, 0x00fda153, 0x0382591d),
    BQ(0x41, 0x007ec228, 0x03069449, 0x007b9161, 0x00f96bb7, 0x0385ac76),
    BQ(0x42, 0x00782258, 0x03a69926, 0x00520011, 0x005966da, 0x03b5dd96),
    { 0x05, 1, 0, { 0x01 } },          // SHUTDOWN = 0: amplifier on (last)
};

IOReturn MultiPAFixup::readReg(UInt8 reg, UInt8 *out, UInt16 len) {
    UInt8 a = reg;
    return nub->writeReadI2C(&a, 1, out, len);
}

// Group switches come from the personality in Info.plist (EnableEQ default true, EnableExtras default false).
static bool groupOn(OSObject *prop, bool dflt) {
    if (prop == kOSBooleanTrue) return true;
    if (prop == kOSBooleanFalse) return false;
    return dflt;
}

// Writes only the registers that are not already correct, then reads each back.
// Returns true when every enabled register holds its target value afterwards.
bool MultiPAFixup::apply(int *written, bool *eqBad) {
    bool eqOn = groupOn(getProperty("EnableEQ"), true);
    bool extraOn = groupOn(getProperty("EnableExtras"), false);
    bool allOk = true;
    *written = 0;
    *eqBad = false;
    for (size_t i = 0; i < sizeof(kItems) / sizeof(kItems[0]); i++) {
        const Item &it = kItems[i];
        if (it.group == 1 && !eqOn) continue;
        if (it.group == 2 && !extraOn) continue;
        UInt8 cur[20] = {0};
        if (readReg(it.reg, cur, it.len) != kIOReturnSuccess) { allOk = false; if (it.group == 1) *eqBad = true; continue; }
        if (memcmp(cur, it.data, it.len) == 0) continue;

        UInt8 w[21];
        w[0] = it.reg;
        memcpy(w + 1, it.data, it.len);
        IOReturn rw = nub->writeI2C(w, 1 + it.len);
        IOSleep(5);
        UInt8 rb[20] = {0};
        IOReturn rr = readReg(it.reg, rb, it.len);
        if (rw == kIOReturnSuccess && rr == kIOReturnSuccess && memcmp(rb, it.data, it.len) == 0) (*written)++;
        else { allOk = false; if (it.group == 1) *eqBad = true; }
    }
    return allOk;
}

// If an EQ block could not be written correctly, put every EQ biquad back to the flat power-on default
// (b0 = 1.0, all other coefficients 0) so the amp is never left with a half-programmed filter.
void MultiPAFixup::restoreFlatEQ() {
    static const UInt8 flat[20] = { 0x00,0x80,0x00,0x00, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0 };
    for (size_t i = 0; i < sizeof(kItems) / sizeof(kItems[0]); i++) {
        if (kItems[i].group != 1) continue;
        UInt8 w[21];
        w[0] = kItems[i].reg;
        memcpy(w + 1, flat, 20);
        nub->writeI2C(w, 21);
        IOSleep(5);
    }
}

void MultiPAFixup::run(const char *tag) {
    if (getProperty("Enable") == kOSBooleanFalse) { setProperty("Status", "disabled"); return; }
    IOLockLock(lock);
    int written = 0, attempt = 0;
    bool ok = false, eqBad = false;
    // The I2C controller can need a moment after wake, so retry a few times.
    for (attempt = 1; attempt <= 8; attempt++) {
        ok = apply(&written, &eqBad);
        if (ok) break;
        IOSleep(400);
    }
    if (!ok && eqBad) restoreFlatEQ();
    char msg[112];
    snprintf(msg, sizeof(msg), "%s: %s%s (attempt %d, %d reg written)", tag, ok ? "OK" : "FAILED",
             (!ok && eqBad) ? " [EQ failed, flat EQ restored]" : "", attempt > 8 ? 8 : attempt, written);
    setProperty("Status", msg);
    IOLockUnlock(lock);
}

void MultiPAFixup::tcEntry(thread_call_param_t self, thread_call_param_t tag) {
    static_cast<MultiPAFixup *>(self)->run(static_cast<const char *>(tag));
}

bool MultiPAFixup::start(IOService *provider) {
    if (!super::start(provider)) return false;
    nub = OSDynamicCast(VoodooI2CDeviceNub, provider);
    if (!nub) return false;
    nub->retain();

    lock = IOLockAlloc();
    tcBoot = thread_call_allocate(&MultiPAFixup::tcEntry, this);
    tcWake = thread_call_allocate(&MultiPAFixup::tcEntry, this);
    if (!lock || !tcBoot || !tcWake) return false;

    PMinit();
    provider->joinPMtree(this);
    static IOPMPowerState states[2] = {
        { kIOPMPowerStateVersion1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
        { kIOPMPowerStateVersion1, kIOPMPowerOn, kIOPMPowerOn, kIOPMPowerOn, 0, 0, 0, 0, 0, 0, 0, 0 }
    };
    registerPowerDriver(this, states, 2);
    pmReady = true;

    setProperty("MultiPAFixupVersion", "1.1.0");
    uint64_t dl;
    clock_interval_to_deadline(1000, kMillisecondScale, &dl);
    thread_call_enter1_delayed(tcBoot, (thread_call_param_t)kTagBoot, dl);

    registerService();
    return true;
}

IOReturn MultiPAFixup::setPowerState(unsigned long state, IOService *) {
    if (state == 0 || !tcWake) return IOPMAckImplied;           // going to sleep: nothing to do
    if (firstPower) { firstPower = false; return IOPMAckImplied; } // initial power-on = boot, handled in start()
    uint64_t dl;
    clock_interval_to_deadline(800, kMillisecondScale, &dl);
    thread_call_enter1_delayed(tcWake, (thread_call_param_t)kTagWake, dl);
    return IOPMAckImplied;
}

void MultiPAFixup::stop(IOService *provider) {
    if (tcBoot) { thread_call_cancel_wait(tcBoot); thread_call_free(tcBoot); tcBoot = nullptr; }
    if (tcWake) { thread_call_cancel_wait(tcWake); thread_call_free(tcWake); tcWake = nullptr; }
    if (pmReady) { PMstop(); pmReady = false; }
    if (lock) { IOLockFree(lock); lock = nullptr; }
    if (nub) { nub->release(); nub = nullptr; }
    super::stop(provider);
}
