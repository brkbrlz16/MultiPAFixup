#include "MultiPAFixup.hpp"

#define super IOService
OSDefineMetaClassAndStructors(MultiPAFixup, IOService)

static const char *kTagBoot = "boot";
static const char *kTagWake = "wake";

// Registers that the Windows driver leaves set (read from the amp after a Windows session) and that
// differ from the amp's power-on defaults. width = bytes, big-endian on the wire. Register 0x05 last.
struct Item { UInt8 reg; UInt8 width; UInt32 val; };
static const Item kItems[] = {
    { 0x07, 2, 0x0200 },
    { 0x02, 1, 0x06 },
    { 0x06, 1, 0x08 },
    { 0x0e, 1, 0x01 },
    { 0x10, 1, 0x21 },
    { 0x18, 1, 0x18 },
    { 0x05, 1, 0x01 },
};

IOReturn MultiPAFixup::readReg(UInt8 reg, UInt8 *out, UInt16 len) {
    UInt8 a = reg;
    return nub->writeReadI2C(&a, 1, out, len);
}

static UInt32 beVal(const UInt8 *p, int w) {
    UInt32 v = 0;
    for (int i = 0; i < w; i++) v = (v << 8) | p[i];
    return v;
}

// Writes only the registers that are not already correct, then reads each back.
// Returns true when every register holds its target value afterwards.
bool MultiPAFixup::apply(int *written) {
    bool allOk = true;
    *written = 0;
    for (size_t i = 0; i < sizeof(kItems) / sizeof(kItems[0]); i++) {
        const Item &it = kItems[i];
        UInt8 cur[4] = {0};
        if (readReg(it.reg, cur, it.width) != kIOReturnSuccess) { allOk = false; continue; }
        if (beVal(cur, it.width) == it.val) continue;

        UInt8 w[5];
        w[0] = it.reg;
        for (int k = 0; k < it.width; k++) w[1 + k] = (it.val >> (8 * (it.width - 1 - k))) & 0xFF;
        IOReturn rw = nub->writeI2C(w, 1 + it.width);
        IOSleep(5);
        UInt8 rb[4] = {0};
        IOReturn rr = readReg(it.reg, rb, it.width);
        if (rw == kIOReturnSuccess && rr == kIOReturnSuccess && beVal(rb, it.width) == it.val) (*written)++;
        else allOk = false;
    }
    return allOk;
}

void MultiPAFixup::run(const char *tag) {
    if (getProperty("Enable") == kOSBooleanFalse) { setProperty("Status", "disabled"); return; }
    IOLockLock(lock);
    int written = 0, attempt = 0;
    bool ok = false;
    // The I2C controller can need a moment after wake, so retry a few times.
    for (attempt = 1; attempt <= 8; attempt++) {
        ok = apply(&written);
        if (ok) break;
        IOSleep(400);
    }
    char msg[96];
    snprintf(msg, sizeof(msg), "%s: %s (attempt %d, %d reg written)", tag, ok ? "OK" : "FAILED", attempt > 8 ? 8 : attempt, written);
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

    setProperty("MultiPAFixupVersion", "1.0.0");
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
