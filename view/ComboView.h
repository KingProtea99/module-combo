#pragma once

#include "combo/sim/Combo.h"

#include <string>
#include <string_view>

// What a move looks like: the animation at this moment, and the values of the chain display (assets/ui/combo_chain.ui).
namespace combo {

// Clip and time for asset::samplePose. Each phase is stretched like its ticks, so the blow in the picture falls on the ticks that
// hit at any attack speed. clip is empty while no move runs or when it has none.
struct Animation {
    std::string_view clip;
    f32 seconds = 0.0f; // at normal attack speed
};

// part: how far the picture is between this tick and the next, 0 to 1
inline Animation animation(const Fighter& f, const Book& book, const mealkit::sim::Table<MoveRow>& table, u32 tick, f32 part = 0.0f) {
    if (!moving(f, book) || f.move >= table.size()) return {};
    const Move& m = book.move[f.move];
    const Timing t = timing(f, book);
    const u32 written[] = {m.windup, m.active, m.recovery}, now[] = {t.windup, t.active, t.recovery};
    f32 at = static_cast<f32>(tick - f.start) + part, ticks = 0.0f;
    for (u32 i = 0; i < 3; ++i) {
        const f32 length = static_cast<f32>(now[i]);
        if (at < length) {
            ticks += static_cast<f32>(written[i]) * at / length;
            break;
        }
        at -= length;
        ticks += static_cast<f32>(written[i]);
    }
    return {table[f.move].animation, ticks / static_cast<f32>(mealkit::reflect::tickRate())};
}

MEALKIT_STRUCT(ChainMoveVm) {
    MEALKIT_FIELD(std::string, text, {}, "Move");
    MEALKIT_FIELD(bool, now, false, "The current one");
};

MEALKIT_STRUCT(ChainNextVm) {
    MEALKIT_FIELD(std::string, button, {}, "Button");
    MEALKIT_FIELD(std::string, text, {}, "The move it starts");
    MEALKIT_FIELD(bool, ready, false, "Pressing it now starts the move");
    MEALKIT_FIELD(bool, needsHit, false, "Opens only once the current move hits somebody");
    MEALKIT_FIELD(bool, remembered, false, "Pressed already, starts when it can");
};

MEALKIT_VIEWMODEL(ChainVm) {
    MEALKIT_FIELD(bool, open, false, "A chain runs");
    MEALKIT_LIST(ChainMoveVm, moves, kChainKept, "Moves so far");
    MEALKIT_LIST(ChainNextVm, next, kButtons, "Buttons that go on");
};

// Text of a key: the strings file line when there is one, otherwise the text itself. strings is anything with has(key) and
// get(key), such as ctx.strings (mealkit::loc::Strings).
template <class Strings>
inline std::string_view textOf(const Strings& strings, const std::string& key) {
    if (key.empty()) return {};
    if (strings.has(key)) return strings.get(key);
    return key;
}

template <class Strings>
inline std::string_view titleOf(const mealkit::sim::Table<MoveRow>& table, u32 move, const Strings& strings) {
    return textOf(strings, table[move].title.empty() ? table.id(move) : table[move].title);
}

// Every frame. A button is listed while a move it starts can still come: its window is open or opens later in the current move.
template <class Strings>
inline void fill(ChainVm& vm, const Fighter& f, const Book& book, const mealkit::sim::Table<MoveRow>& table, u32 tick, const Strings& strings) {
    vm.open = moving(f, book) && book.count <= table.size();
    vm.movesCount = vm.nextCount = 0;
    if (!vm.open) return;
    const u32 kept = f.chainLength < kChainKept ? f.chainLength : kChainKept;
    for (u32 i = 0; i < kept; ++i) {
        if (f.chain[i] >= book.count) continue;
        ChainMoveVm& out = vm.moves[vm.movesCount++];
        out.text.assign(titleOf(table, f.chain[i], strings));
        out.now = i + 1 == kept;
    }
    const u32 at = tick - f.start;
    for (u32 button = 1; button <= kButtons; ++button) {
        u32 move = next(f, book, button, tick), opens = kNone;
        const bool ready = move != kNone;
        bool needsHit = false;
        for (u32 i = 0; i < book.count && !ready; ++i) {
            const Move& m = book.move[i];
            for (u32 a = 0; a < m.afterCount && m.button == button; ++a) {
                if (m.after[a].move != f.move) continue;
                const Window w = window(f, book, m.after[a]);
                if (at > w.until || w.from >= opens) continue; // over, or another one comes first
                const bool waits = m.after[a].onHit && !f.victims;
                if (waits && phase(f, book, tick) == Phase::Recovery) continue; // it missed
                move = i;
                opens = w.from;
                needsHit = waits;
            }
        }
        if (move == kNone) continue;
        ChainNextVm& out = vm.next[vm.nextCount++];
        const std::string key = "combo.button" + std::to_string(button);
        if (strings.has(key)) out.button.assign(strings.get(key));
        else out.button = std::to_string(button);
        out.text.assign(titleOf(table, move, strings));
        out.ready = ready;
        out.needsHit = needsHit;
        out.remembered = f.button == button;
    }
}

} // namespace combo
