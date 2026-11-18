// MultiPAFixup - re-initialises the Huawei "MultiPA" speaker amplifier (RT9119, ACPI HWSP0001, I2C 0x1A)
// at boot and after every sleep/wake on macOS. See README.md for the full story.
#ifndef MultiPAFixup_hpp
#define MultiPAFixup_hpp

#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/thread_call.h>
#include "VoodooI2CDeviceNub.hpp"

class MultiPAFixup : public IOService {
    OSDeclareDefaultStructors(MultiPAFixup)

public:
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    IOReturn setPowerState(unsigned long state, IOService *dev) override;

private:
    VoodooI2CDeviceNub *nub {nullptr};
    thread_call_t tcBoot {nullptr};
    thread_call_t tcWake {nullptr};
    IOLock *lock {nullptr};
    bool pmReady {false};
    bool firstPower {true};

    IOReturn readReg(UInt8 reg, UInt8 *out, UInt16 len);
    bool apply(int *written, bool *eqBad);
    void restoreFlatEQ();
    void run(const char *tag);
    static void tcEntry(thread_call_param_t self, thread_call_param_t tag);
};

#endif
