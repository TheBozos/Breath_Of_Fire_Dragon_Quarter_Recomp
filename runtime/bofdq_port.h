// Breath of Fire: Dragon Quarter's native port boundary.
#pragma once
#include "bozo/libs/libraries.h"
#include "bozo/port.h"
#include "bozo/state.h"
#include <cstddef>
#include <cstdint>

namespace bofdq
{
    // The port's overrides (registerFunction at resident addresses only: the overlay slots are shared).
    void install(Runtime &rt, bozo::port::Registry &registry);
    // The IOP sound modules (runtime/bofdq_audio.cpp): module loads, SIF transfers, the driver's EE service.
    void installAudio(bozo::libs::Libraries &libraries, uint8_t *eeRam);
} // namespace bofdq
