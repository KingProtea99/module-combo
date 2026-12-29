// Registers combo for module composition (docs/index.md "Designer surface")
#include "combo/sim/ComboSystem.h"

#include "mealkit/core/SystemRegistry.h"

namespace combo {
namespace {

using mealkit::systems::Components;
using mealkit::systems::Context;
using mealkit::systems::FileNames;
using mealkit::systems::kNoObject;
using mealkit::systems::SourceFile;

enum Event : u32 { kStarted, kActive, kHit, kLanded, kEnded, kFinished, kDropped };
enum Action : u32 { kPress, kReportHit, kInterrupt };
enum Input : u32 { kAttackSpeed, kSpeed };

bool read(Files& out, const std::vector<SourceFile>& files, FileNames& names, std::vector<std::string>& errors) {
    const bool ok = load(out, files, errors);
    names.events = out.table.ids;
    return ok;
}

void report(Context& c, u32 slot, const Files& files, const Changes& changes) {
    for (const Change& change : changes) {
        u32 event = kStarted;
        switch (change.what) {
        case What::Started: break;
        case What::Active: event = kActive; break;
        case What::Ended: event = kEnded; break;
        case What::Finished: event = kFinished; break;
        case What::Dropped: event = kDropped; break;
        }
        c.emit(event, slot, kNoObject, 1.0f, files.name(change.move));
    }
}

void attach(Context& c, Combo& u, u32) { u.files = c.dataAs<Files>().numbering; }

// Moves added, removed or renamed while the match runs (solo play) are numbered differently: the chain is gone, without an event
// because its name may be gone too
void follow(Context& c, Combo& u) {
    if (u.files == c.dataAs<Files>().numbering) return;
    u.files = c.dataAs<Files>().numbering;
    detail::endChain(u.fighter);
    u.moveSpeed = kOne;
}

// An input that is fed no longer (its wire was taken off during solo play) is 1 again. One that never was keeps what the game set
void unfed(Combo& u) {
    const u32 gone = u.wired & ~u.fed;
    if (gone >> kAttackSpeed & 1u) setAttackSpeed(u.fighter, 1.0f);
    if (gone >> kSpeed & 1u) u.fedSpeed = kOne;
    u.wired = u.fed;
    u.fed = 0;
}

void stepAll(Context& c, Components<Combo> all) {
    const Files& files = c.dataAs<Files>();
    all.forEach([&](Combo& u, u32 slot) {
        unfed(u);
        follow(c, u);
        report(c, slot, files, step(u.fighter, files.book, c.tuningAs<Tuning>().buffer.value, c.tick));
        u.moveSpeed = moveSpeed(u.fighter, files.book);
    });
}

// A whole number from 0 to below end; end when the amount is anything else
u32 whole(f32 amount, u32 end) {
    if (!(amount >= 0.0f && amount < static_cast<f32>(end))) return end;
    const u32 n = static_cast<u32>(amount);
    return static_cast<f32>(n) == amount ? n : end;
}

// amount: the button for press, the slot of who was hit for hit
bool act(Context& c, Combo& u, u32 slot, u32 action, f32 amount) {
    const Files& files = c.dataAs<Files>();
    follow(c, u);
    switch (action) {
    case kPress: return press(u.fighter, whole(amount, kButtons + 1), c.tick);
    case kReportHit: {
        const u32 victim = whole(amount, kMaxVictims);
        if (!tryHit(u.fighter, files.book, victim, c.tick)) return false;
        c.emit(kHit, slot, victim, files.book.move[u.fighter.move].damage, files.name(u.fighter.move));
        c.emit(kLanded, slot, victim, 1.0f, files.name(u.fighter.move));
        return true;
    }
    case kInterrupt: {
        const u32 waiting = u.fighter.stagger.readyTick;
        const Changes changes = interrupt(u.fighter, files.book, c.duration ? c.duration : c.tuningAs<Tuning>().stagger.value, c.tick);
        u.moveSpeed = kOne;
        report(c, slot, files, changes);
        return changes || u.fighter.stagger.readyTick != waiting;
    }
    default: return false;
    }
}

void input(Combo& u, u32 index, f32 value) {
    u.fed |= 1u << index;
    if (index == kAttackSpeed) setAttackSpeed(u.fighter, value);
    else u.fedSpeed = thousandths(value, 0, 100 * kOne);
}

// speed: what was fed in times what the move allows
f32 output(const Combo& u, u32) { return static_cast<f32>(u.fedSpeed) / 1000.0f * (static_cast<f32>(u.moveSpeed) / 1000.0f); } // const-ok: fixed point

} // namespace

MEALKIT_SYSTEM(combo, "combo") {
    system.component<Combo>();
    system.tuningType<Tuning>();
    system.files<Files, &read>("combo", ".combo");
    system.events = {"started", "active", "hit", "landed", "ended", "finished", "dropped"};
    system.actions = {"press", "hit", "interrupt"};
    system.inputs = {"attackSpeed", "speed"};
    system.outputs = {"speed"};
    system.onInit<Combo, &attach>();
    system.onStep<Combo, &stepAll>();
    system.onAct<Combo, &act>();
    system.onInput<Combo, &input>();
    system.onOutput<Combo, &output>();
}

} // namespace combo
