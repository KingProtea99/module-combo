#pragma once

#include "mealkit/core/Reflect.h"
#include "mealkit/sim/Table.h"
#include "mealkit/sim/TickTimer.h"

#include <string>
#include <vector>

// Attack chains (docs/index.md): a move has a windup, ticks in which it hits, and a recovery. Which move a press starts depends on
// the move before it and on when the press comes. The moves are rows (MoveRow, read from assets/combo/*.combo by ComboFiles.h);
// compile() turns them into a Book without strings, the same on every peer. The state (Fighter) goes in a Pawn.
// Who stands in the way of a hit is the game's job (a physics query, in slot order): it asks hitActive() and reports with tryHit().
//
// Each tick: press() for buttons that went down, step(), then the hits. A move that starts on tick s with windup w, active a and
// recovery r hits on the ticks s+w .. s+w+a-1 and is over on tick s+w+a+r.
namespace combo {

using mealkit::f32;
using mealkit::u32;
using mealkit::u64;
using mealkit::u8;

inline constexpr u32 kMaxMoves = 32;
inline constexpr u32 kMaxAfter = 3;
inline constexpr u32 kButtons = 4;
inline constexpr u32 kMaxVictims = 64; // slots 0 to 63
inline constexpr u32 kChainKept = 8;
inline constexpr u32 kNone = 0xFFFFFFFFu;
inline constexpr u32 kOne = 1000; // speeds are whole thousandths

// ---------------------------------------------------------------- What a designer writes

MEALKIT_STRUCT(AfterRow) {
    MEALKIT_FIELD(std::string, move, "", "The earlier move (empty: not used)");
    MEALKIT_FIELD(mealkit::Ticks, from, {}, "May start from this time in the earlier move (s, 0: once its hits are over)");
    MEALKIT_FIELD(mealkit::Ticks, until, {}, "May start until this time in the earlier move (s, 0: its end)");
    MEALKIT_FIELD(bool, onHit, false, "Only when the earlier move hit somebody");
};

MEALKIT_STRUCT(MoveRow) {
    MEALKIT_VIEW_FIELD(std::string, title, "", "Name on the screen (or a strings key, empty: the move's own name)");
    MEALKIT_FIELD(u32, button, 1, "Button|range=1..4");
    MEALKIT_ARRAY(AfterRow, kMaxAfter, after, "Follows (none: it opens a chain)");
    MEALKIT_FIELD(mealkit::Ticks, windup, {}, "Before it hits (s)");
    MEALKIT_FIELD(mealkit::Ticks, active, {}, "Hits for (s, 0: a move that hits nobody)");
    MEALKIT_FIELD(mealkit::Ticks, recovery, {}, "After its hits (s)");
    MEALKIT_FIELD(f32, damage, 0.0f, "Damage (points)");
    MEALKIT_FIELD(f32, moveSpeed, 1.0f, "Movement speed while it lasts (1: normal, 0: stands still)");
    MEALKIT_VIEW_FIELD(std::string, animation, "", "Animation clip");
};

// ---------------------------------------------------------------- Rules used by the simulation (no strings, not state)

struct After {
    u32 move = kNone;
    u32 from = 0, until = 0; // ticks into that move at normal attack speed, both included
    bool onHit = false;
};

struct Move {
    u32 button = 1;
    u32 windup = 0, active = 0, recovery = 0; // ticks at normal attack speed
    f32 damage = 0.0f;                        // points
    u32 moveSpeed = kOne;
    u32 afterCount = 0; // 0: opens a chain
    After after[kMaxAfter];
    bool last = true; // no move follows it
};

struct Book {
    Move move[kMaxMoves];
    u32 count = 0;
};

// The phases of one move at an attack speed. A phase that exists keeps at least one tick
struct Timing {
    u32 windup = 0, active = 0, recovery = 0;
    u32 total() const { return windup + active + recovery; }
};

// ---------------------------------------------------------------- State

MEALKIT_ENUM(Phase, u8, None, Windup, Active, Recovery)

MEALKIT_STRUCT(Fighter) {
    MEALKIT_FIELD(u32, move, kNone, "Current move (index, none: 4294967295)");
    MEALKIT_FIELD(u32, start, 0, "Tick it started on");
    MEALKIT_FIELD(u32, speed, kOne, "Attack speed it started with (1000 = 1)");
    MEALKIT_FIELD(bool, reached, false, "Its hits have begun");
    MEALKIT_FIELD(u64, victims, 0, "Who it hit already, one bit per slot");
    MEALKIT_FIELD(u32, button, 0, "Remembered press (0: none)");
    MEALKIT_FIELD(u32, pressed, 0, "Tick of that press");
    MEALKIT_FIELD(mealkit::sim::TickTimer, stagger, {}, "No move starts before");
    MEALKIT_FIELD(u32, attackSpeed, kOne, "Attack speed for the next move (1000 = 1)");
    MEALKIT_FIELD(u32, chainLength, 0, "Moves in this chain");
    MEALKIT_ARRAY(u8, kChainKept, chain, "The last of them (index)");
};

// ---------------------------------------------------------------- What happened

// Every started move ends once. Finished: the chain ended with a move that nothing follows. Dropped: it ended before that, because
// no press came in time or because of interrupt().
MEALKIT_ENUM(What, u8, Started, Active, Ended, Finished, Dropped)

struct Change {
    What what = What::Started;
    u32 move = kNone;
};

// The changes of one call, in the order they happened
struct Changes {
    static constexpr u32 kCapacity = 4; // a chain ends (2) and the next one starts and hits at once (2)
    Change change[kCapacity];
    u32 count = 0;

    void add(What what, u32 move) {
        if (count < kCapacity) change[count++] = {what, move};
    }
    const Change* begin() const { return change; }
    const Change* end() const { return change + count; }
    explicit operator bool() const { return count > 0; }
};

// ---------------------------------------------------------------- Time

// A multiplier as written in tables and wires to thousandths. What isn't a number counts as 1
inline u32 thousandths(f32 v, u32 low, u32 high) {
    if (v != v) return kOne;
    const f32 scaled = v * 1000.0f + 0.5f; // const-ok: fixed-point scale
    if (!(scaled > static_cast<f32>(low))) return low;
    return scaled < static_cast<f32>(high) ? static_cast<u32>(scaled) : high;
}

inline Timing timing(const Move& m, u32 speed) {
    const auto scaled = [speed](u32 ticks) -> u32 {
        if (ticks == 0 || speed == 0) return ticks;
        const u64 t = (static_cast<u64>(ticks) * kOne + speed / 2) / speed;
        return t < 1 ? 1u : static_cast<u32>(t);
    };
    return {scaled(m.windup), scaled(m.active), scaled(m.recovery)};
}

// A time in the move as written, at the timing it has now: each phase is stretched by itself, so a window that opens with the
// recovery still does so at any attack speed
inline u32 placed(const Move& m, const Timing& t, u32 at, bool roundUp) {
    const u32 written[] = {m.windup, m.active, m.recovery}, now[] = {t.windup, t.active, t.recovery};
    u32 before = 0;
    for (u32 i = 0; i < 3; ++i) {
        if (at <= written[i]) return written[i] ? before + static_cast<u32>((static_cast<u64>(at) * now[i] + (roundUp ? written[i] - 1 : 0)) / written[i]) : before;
        at -= written[i];
        before += now[i];
    }
    return before;
}

// ---------------------------------------------------------------- Loading

// Longest phase. Keeps every sum far inside u32, also at the slowest attack speed
inline u32 maxPhase() { return mealkit::Ticks::seconds(60.0f).value; } // const-ok: a limit, not a rule

// Rows to a Book. Problems go to errors as "<where[i]><move>: message" (where: "sword.combo(3): " per row, may be empty). false
// leaves the book empty: no moves rather than half a chain.
inline bool compile(const mealkit::sim::Table<MoveRow>& table, Book& book, std::vector<std::string>& errors, const std::vector<std::string>& where = {}) {
    book = {};
    const size_t before = errors.size();
    const auto problem = [&](u32 m, const std::string& message) { errors.push_back((m < where.size() ? where[m] : std::string()) + table.id(m) + ": " + message); };
    const auto seconds = [](u32 ticks) {
        const u32 hundredths = static_cast<u32>((static_cast<u64>(ticks) * 100 + mealkit::reflect::tickRate() / 2) / mealkit::reflect::tickRate());
        return std::to_string(hundredths / 100) + (hundredths % 100 < 10 ? ".0" : ".") + std::to_string(hundredths % 100) + " s";
    };
    if (table.size() > kMaxMoves) {
        errors.push_back("combo: " + std::to_string(table.size()) + " moves, at most " + std::to_string(kMaxMoves));
        return false;
    }
    book.count = table.size();
    for (u32 i = 0; i < book.count; ++i) {
        const MoveRow& row = table[i];
        Move& m = book.move[i];
        m.button = row.button;
        m.windup = row.windup.value;
        m.active = row.active.value;
        m.recovery = row.recovery.value;
        m.damage = row.damage;
        m.moveSpeed = thousandths(row.moveSpeed, 0, 10 * kOne);
        if (m.button < 1 || m.button > kButtons) problem(i, "button " + std::to_string(m.button) + ", there are 1 to " + std::to_string(kButtons));
        if (m.windup > maxPhase() || m.active > maxPhase() || m.recovery > maxPhase()) problem(i, "windup, active and recovery are at most 60 s each");
        else if (m.windup + m.active + m.recovery == 0) problem(i, "takes no time (windup, active and recovery are 0)");
        if (!(m.damage >= 0.0f && m.damage <= 1.0e6f)) problem(i, "damage has to be 0 to 1000000"); // const-ok: a limit
        else if (m.damage > 0.0f && m.active == 0) problem(i, "has damage but no active time, so it never hits");
        if (!(row.moveSpeed >= 0.0f && row.moveSpeed <= 10.0f)) problem(i, "moveSpeed has to be 0 to 10"); // const-ok: a limit
    }
    if (errors.size() == before) { // windows need the times above
        for (u32 i = 0; i < book.count; ++i) {
            Move& m = book.move[i];
            for (u32 a = 0; a < kMaxAfter; ++a) {
                const AfterRow& row = table[i].after[a];
                const std::string which = "after[" + std::to_string(a) + "] ";
                if (row.move.empty()) {
                    if (row.from.value || row.until.value || row.onHit) problem(i, which + "says when but not which move");
                    continue;
                }
                const u32 earlier = table.find(row.move);
                if (earlier == mealkit::kNoRow) {
                    problem(i, which + "is an unknown move '" + row.move + "'");
                    continue;
                }
                Move& e = book.move[earlier];
                e.last = false;
                const u32 total = e.windup + e.active + e.recovery;
                After& out = m.after[m.afterCount++];
                out = {earlier, row.from.value ? row.from.value : e.windup + e.active, row.until.value ? row.until.value : total, row.onHit};
                // Three phases and a time, each rounded to ticks, can differ by two for the same moment
                if (out.from > total + 2 || out.until > total + 2) problem(i, which + "is about a time after '" + row.move + "' is over (" + seconds(total) + ")");
                out.from = out.from < total ? out.from : total;
                out.until = out.until < total ? out.until : total;
                if (out.until < out.from) problem(i, which + "never opens: until (" + seconds(out.until) + ") is before from (" + seconds(out.from) + ")");
                else if (out.onHit && e.active == 0) problem(i, which + "never opens: '" + row.move + "' hits nobody");
                else if (out.onHit && out.until <= e.windup) problem(i, which + "never opens: it closes before '" + row.move + "' can hit (" + seconds(e.windup) + ")");
            }
        }
    }
    if (errors.size() == before) {
        // The same press at the same moment has one meaning
        for (u32 i = 0; i < book.count; ++i)
            for (u32 j = i + 1; j < book.count; ++j) {
                const Move &a = book.move[i], &b = book.move[j];
                if (a.button != b.button) continue;
                if (a.afterCount == 0 && b.afterCount == 0) problem(j, "opens a chain with button " + std::to_string(b.button) + ", as '" + table.id(i) + "' does");
                bool said = false;
                for (u32 x = 0; x < a.afterCount; ++x)
                    for (u32 y = 0; y < b.afterCount && !said; ++y) {
                        const After &p = a.after[x], &q = b.after[y];
                        if (p.move != q.move || p.from > q.until || q.from > p.until) continue;
                        problem(j, "follows '" + table.id(q.move) + "' with button " + std::to_string(b.button) + " at the same time as '" + table.id(i) + "'");
                        said = true;
                    }
            }
        // Moves that only follow each other never start
        bool reached[kMaxMoves] = {};
        for (u32 round = 0; round < book.count; ++round)
            for (u32 i = 0; i < book.count; ++i) {
                if (book.move[i].afterCount == 0) reached[i] = true;
                for (u32 a = 0; a < book.move[i].afterCount; ++a) reached[i] = reached[i] || reached[book.move[i].after[a].move];
            }
        for (u32 i = 0; i < book.count; ++i)
            if (!reached[i]) problem(i, "never starts: no chain that begins with an opener leads to it");
    }
    if (errors.size() == before) return true;
    book = {};
    return false;
}

// ---------------------------------------------------------------- Questions

inline bool moving(const Fighter& f, const Book& book) { return f.move < book.count; }

inline Timing timing(const Fighter& f, const Book& book) { return moving(f, book) ? timing(book.move[f.move], f.speed) : Timing{}; }

inline Phase phase(const Fighter& f, const Book& book, u32 tick) {
    if (!moving(f, book)) return Phase::None;
    const Timing t = timing(f, book);
    const u32 at = tick - f.start;
    if (at < t.windup) return Phase::Windup;
    if (at < t.windup + t.active) return Phase::Active;
    return at < t.total() ? Phase::Recovery : Phase::None;
}

// 0 when the move starts to 1 when it is over
inline f32 progress(const Fighter& f, const Book& book, u32 tick) {
    const u32 total = timing(f, book).total(), at = tick - f.start;
    if (total == 0) return 0.0f;
    return at < total ? static_cast<f32>(at) / static_cast<f32>(total) : 1.0f;
}

// The move hits on this tick: look for who is in the way
inline bool hitActive(const Fighter& f, const Book& book, u32 tick) { return phase(f, book, tick) == Phase::Active; }

// Movement multiplier of the current move (1000 = 1)
inline u32 moveSpeed(const Fighter& f, const Book& book) { return moving(f, book) ? book.move[f.move].moveSpeed : kOne; }

// When a follow-up of the current move may start, in ticks after that move's start, both included
struct Window {
    u32 from = 0, until = 0;
};
inline Window window(const Fighter& f, const Book& book, const After& after) {
    const Move& m = book.move[f.move];
    const Timing t = timing(f, book);
    const u32 from = placed(m, t, after.from, false), until = placed(m, t, after.until, true);
    Window w;
    w.from = from < 1 ? 1 : from; // one move a tick
    w.until = until < w.from ? w.from : until;
    return w;
}

// The move that pressing this button starts on this tick (kNone: none). After rounding at a high attack speed two windows can touch:
// the move written first counts
inline u32 next(const Fighter& f, const Book& book, u32 button, u32 tick) {
    const bool busy = moving(f, book);
    if (!busy && !f.stagger.ready(tick)) return kNone;
    for (u32 i = 0; i < book.count; ++i) {
        const Move& m = book.move[i];
        if (m.button != button) continue;
        if (!busy) {
            if (m.afterCount == 0) return i;
            continue;
        }
        for (u32 a = 0; a < m.afterCount; ++a) {
            if (m.after[a].move != f.move || (m.after[a].onHit && !f.victims)) continue;
            const Window w = window(f, book, m.after[a]);
            const u32 at = tick - f.start;
            if (at >= w.from && at <= w.until) return i;
        }
    }
    return kNone;
}

// ---------------------------------------------------------------- Rules

// Attack speed for moves that start from now on: 2 = twice as fast. Between 0.1 and 10; the current move keeps its own
inline void setAttackSpeed(Fighter& f, f32 multiplier) { f.attackSpeed = thousandths(multiplier, kOne / 10, 10 * kOne); }

// A button (1 to 4) went down on this tick. Held buttons are not presses: call it once each time. step() uses it, on this tick or
// while it is remembered; a newer press replaces it.
inline bool press(Fighter& f, u32 button, u32 tick) {
    if (button < 1 || button > kButtons) return false;
    f.button = button;
    f.pressed = tick;
    return true;
}

namespace detail {

inline void begin(Fighter& f, u32 move, u32 tick, Changes& changes) {
    f.move = move;
    f.start = tick;
    f.speed = f.attackSpeed;
    f.reached = false;
    f.victims = 0;
    f.button = 0;
    if (f.chainLength >= kChainKept)
        for (u32 i = 1; i < kChainKept; ++i) f.chain[i - 1] = f.chain[i];
    f.chain[f.chainLength < kChainKept ? f.chainLength : kChainKept - 1] = static_cast<u8>(move);
    if (f.chainLength < 0xFFFFFFFFu) ++f.chainLength;
    changes.add(What::Started, move);
}

inline void endChain(Fighter& f) {
    f.move = kNone;
    f.start = 0;
    f.speed = kOne;
    f.reached = false;
    f.victims = 0;
    f.chainLength = 0;
    f.chain = {};
}

} // namespace detail

// Once per tick, after the presses: goes on to the next move, ends a chain, starts one. buffer: how many ticks a press is
// remembered (0: it counts only on its own tick). A second call on the same tick changes nothing.
inline Changes step(Fighter& f, const Book& book, u32 buffer, u32 tick) {
    Changes changes;
    if (f.move != kNone && !moving(f, book)) detail::endChain(f); // another book without that move
    if (f.button && tick - f.pressed > buffer) f.button = 0;
    if (moving(f, book)) {
        const u32 current = f.move, follow = f.button ? next(f, book, f.button, tick) : kNone;
        if (follow != kNone) {
            changes.add(What::Ended, current);
            detail::begin(f, follow, tick, changes);
        } else if (tick - f.start >= timing(f, book).total()) {
            changes.add(What::Ended, current);
            changes.add(book.move[current].last ? What::Finished : What::Dropped, current);
            detail::endChain(f);
        }
    }
    if (!moving(f, book) && f.button)
        if (const u32 opener = next(f, book, f.button, tick); opener != kNone) detail::begin(f, opener, tick, changes);
    if (!f.reached && hitActive(f, book, tick)) {
        f.reached = true;
        changes.add(What::Active, f.move);
    }
    return changes;
}

// The move touched the object in this slot (0 to 63). true once per object and move, and only while the move hits: do the damage then.
inline bool tryHit(Fighter& f, const Book& book, u32 victim, u32 tick) {
    if (victim >= kMaxVictims || !hitActive(f, book, tick)) return false;
    const u64 bit = u64{1} << victim;
    if (f.victims & bit) return false;
    f.victims |= bit;
    return true;
}

// Ends the chain at once and forgets the press (staggered, stunned, dead). No move starts for the next stagger ticks; a longer
// wait that already runs stays. A press in that time is remembered as always.
inline Changes interrupt(Fighter& f, const Book& book, u32 stagger, u32 tick) {
    Changes changes;
    if (moving(f, book)) {
        changes.add(What::Ended, f.move);
        changes.add(What::Dropped, f.move);
    }
    detail::endChain(f);
    f.button = 0;
    const u32 room = 0xFFFFFFFFu - tick;
    const u32 ready = tick + (stagger < room ? stagger : room);
    if (stagger && ready > f.stagger.readyTick) f.stagger.readyTick = ready;
    return changes;
}

} // namespace combo
