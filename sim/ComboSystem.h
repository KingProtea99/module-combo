#pragma once

#include "combo/sim/ComboFiles.h"

#include "mealkit/core/Composition.h"

// The registered system (sim/ComboSystem.cpp, docs/index.md "Designer surface"): its moves are the project's assets/combo/*.combo
// files. Rules and view code read them with runner.fileData<combo::Files>("combo")
namespace combo {

MEALKIT_STRUCT(Tuning) {
    MEALKIT_FIELD(mealkit::Ticks, buffer, mealkit::Ticks::seconds(0.2f), "A press is remembered for (s)");
    MEALKIT_FIELD(mealkit::Ticks, stagger, mealkit::Ticks::seconds(0.3f), "No move starts after an interruption for (s)");
};

// State of one object
MEALKIT_STRUCT(Combo) {
    MEALKIT_FIELD(Fighter, fighter, {}, "Fighter");
    MEALKIT_FIELD(u32, files, 0, "Which move files the numbers belong to (edited ones end the chain)");
    MEALKIT_FIELD(u32, fedSpeed, kOne, "Movement speed from another system (1000 = 1)");
    MEALKIT_FIELD(u32, moveSpeed, kOne, "Movement speed of the current move (1000 = 1)");
    MEALKIT_FIELD(u32, fed, 0, "Inputs another system gave since the last step (a bit each)");
    MEALKIT_FIELD(u32, wired, 0, "Inputs it gave before the last step");
};

inline const Combo* comboOf(const mealkit::systems::ComponentStore& parts, const char* kind, u32 slot) { return parts.find<Combo>(kind, slot, "combo"); }

} // namespace combo
