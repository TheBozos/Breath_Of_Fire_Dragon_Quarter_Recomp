// Breath of Fire: Dragon Quarter's native port boundary.
#pragma once
#include "bozo/libs/libraries.h"
#include "bozo/port.h"
#include "bozo/state.h"
#include <cstddef>
#include <cstdint>
#include <string>

namespace bofdq
{
    // The port's overrides (registerFunction at resident addresses only: the overlay slots are shared).
    void install(Runtime &rt, bozo::port::Registry &registry);
    // The overlay modules (game00.bin, commu00.bin, the magic, the areas), generated from the player's disc
    // (tools/bofdq_modules_gen.py): each callable while its header is at its load address. Returns how many.
    size_t registerModules(Runtime &rt);
    // The IOP sound modules (runtime/bofdq_audio.cpp): module loads, SIF transfers, the driver's EE service.
    void installAudio(bozo::libs::Libraries &libraries, uint8_t *eeRam);
    void audioState(bozo::state::Archive &a);
    std::string audioUnsaveable();
    // The port's save-state section (runtime/bofdq_state.cpp): the sound modules' IOP host, the texture store, VU1.
    void installState(bozo::state::Sections &sections);
} // namespace bofdq

namespace bofdq::motion
{
    // A motion change that interrupts another's fade fades from the pose on screen (runtime/bofdq_motion.cpp).
    void install(bozo::port::Registry &registry);
    void frame(); // a game frame ended
} // namespace bofdq::motion
