// Breath of Fire: Dragon Quarter's save-state section (bozo/state.h): what the engine's own sections do not hold. The
// engine saves the EE runtime, the kernel, the libraries and the host; the port adds the sound modules' IOP host
// (compiled IRX), the texture store (the GS's local memory as the game filled it) and VIF1 / VU1 (the programs keep
// their registers and data memory between frames). The GS's registers are not kept: the game sets them again each
// frame (its draw environment and every packet's own).
#include "bofdq_gs.h"
#include "bofdq_port.h"
#include "bofdq_vu1.h"

#include <string>

namespace bofdq
{
    void installState(bozo::state::Sections &sections)
    {
        sections.add({"bofdq",
                      [](bozo::state::Archive &a)
                      {
                          audioState(a);
                          bofdq::tex::state(a);
                          bofdq::vu1::state(a);
                      },
                      [] { return audioUnsaveable(); }});
    }
} // namespace bofdq
