// Three moves on button 1 and two on button 2, against a dummy: the timeline shows each move's phases, when the next press goes on, and
// how long a press that came too early is remembered.
#include "combo/sim/ComboFiles.h"
#include "combo/view/ComboView.h"

#include "mealkit/editor/ModuleDemo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

using mealkit::f32;
using mealkit::u32;
using namespace combo;
using mealkit::editor::ModuleDemo;

const char* const kMoves = "@format combo 1\n"
                           "move slash\n"
                           "  title Slash\n"
                           "  windup 0.25\n"
                           "  active 0.15\n"
                           "  recovery 0.5\n"
                           "  damage 10\n"
                           "move backslash\n"
                           "  title Back slash\n"
                           "  after[0].move slash\n"
                           "  windup 0.2\n"
                           "  active 0.15\n"
                           "  recovery 0.55\n"
                           "  damage 12\n"
                           "move overhead\n"
                           "  title Overhead\n"
                           "  after[0].move backslash\n"
                           "  windup 0.4\n"
                           "  active 0.2\n"
                           "  recovery 0.6\n"
                           "  damage 30\n"
                           "move kick\n"
                           "  title Kick\n"
                           "  button 2\n"
                           "  after[0].move slash\n"
                           "  after[0].from 0.28\n"
                           "  after[0].onHit true\n"
                           "  windup 0.15\n"
                           "  active 0.15\n"
                           "  recovery 0.4\n"
                           "  damage 8\n"
                           "move spin\n"
                           "  title Spin\n"
                           "  button 2\n"
                           "  after[0].move backslash\n"
                           "  after[1].move kick\n"
                           "  windup 0.3\n"
                           "  active 0.35\n"
                           "  recovery 0.5\n"
                           "  damage 20\n";

constexpr f32 kDummyHealth = 100.0f;
constexpr ImU32 kWindup = IM_COL32(214, 164, 72, 255), kActive = IM_COL32(222, 84, 72, 255), kRecovery = IM_COL32(84, 112, 150, 255), kWindow = IM_COL32(88, 176, 120, 255);

// What the timeline remembers of moves that are over (the state itself keeps only the current one)
struct Past {
    u32 move = 0, start = 0, end = 0; // end 0: still running
    Timing timing;
    std::vector<u32> hits;
};
struct Press {
    u32 button = 0, tick = 0, end = 0; // end 0: still remembered
};

struct Demo {
    Files files;
    Fighter fighter;
    std::vector<Past> moves;
    std::vector<Press> presses;
    f32 health = kDummyHealth;
    u32 struck = 0; // tick of the last hit
};

void swordsman(const ModuleDemo::Canvas& c, const Demo& d, bool inReach, u32 tick) {
    const f32 ground = c.size.y - 14.0f, x = c.size.x * 0.40f, dummy = inReach ? x + 96.0f : x + 210.0f;
    const ImU32 body = ImGui::GetColorU32(ImGuiCol_Text), dim = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    c.draw->AddLine(c(14.0f, ground), c(c.size.x - 14.0f, ground), dim, 1.0f);
    const auto person = [&](f32 at, f32 lean, ImU32 color) {
        c.draw->AddLine(c(at, ground - 30.0f), c(at - 10.0f, ground), color, 4.0f);
        c.draw->AddLine(c(at, ground - 30.0f), c(at + 10.0f, ground), color, 4.0f);
        c.draw->AddLine(c(at, ground - 30.0f), c(at + lean, ground - 62.0f), color, 5.0f);
        c.draw->AddCircleFilled(c(at + lean * 1.3f, ground - 74.0f), 10.0f, color);
    };
    // The blade goes back in the windup, across while the move hits, and home in the recovery
    const Phase now = phase(d.fighter, d.files.book, tick);
    const Timing t = timing(d.fighter, d.files.book);
    const f32 at = static_cast<f32>(tick - d.fighter.start);
    const f32 kRest = -1.25f, kBack = -2.4f, kThrough = 0.25f;
    f32 angle = kRest;
    ImU32 blade = dim;
    if (now == Phase::Windup) angle = kRest + (kBack - kRest) * at / static_cast<f32>(t.windup), blade = kWindup;
    if (now == Phase::Active) angle = kBack + (kThrough - kBack) * (at - static_cast<f32>(t.windup) + 1.0f) / static_cast<f32>(t.active), blade = kActive;
    if (now == Phase::Recovery) angle = kThrough + (kRest - kThrough) * (at - static_cast<f32>(t.windup + t.active)) / static_cast<f32>(t.recovery), blade = kRecovery;
    const f32 lean = now == Phase::Active ? 12.0f : now == Phase::Windup ? -4.0f : 3.0f;
    person(x, lean, body);
    const ImVec2 hand = c(x + lean + 14.0f, ground - 50.0f);
    c.draw->AddLine(c(x + lean, ground - 56.0f), hand, body, 4.0f);
    if (now == Phase::Active) {
        c.draw->PathArcTo(hand, 62.0f, kBack, angle, 24);
        c.draw->PathStroke(IM_COL32(222, 84, 72, 110), 0, 8.0f);
    }
    c.draw->AddLine(hand, ImVec2(hand.x + 66.0f * std::cos(angle), hand.y + 66.0f * std::sin(angle)), blade, 5.0f);
    const bool struck = d.struck && tick - d.struck < 5;
    person(dummy, struck ? 10.0f : 0.0f, struck ? kActive : dim);
    c.draw->AddRectFilled(c(dummy - 34.0f, ground - 100.0f), c(dummy + 34.0f, ground - 93.0f), IM_COL32(0, 0, 0, 120), 3.0f);
    c.draw->AddRectFilled(c(dummy - 34.0f, ground - 100.0f), c(dummy - 34.0f + 68.0f * d.health / kDummyHealth, ground - 93.0f), kActive, 3.0f);
    const char* words = moving(d.fighter, d.files.book) ? d.files.table[d.fighter.move].title.c_str() : d.fighter.stagger.ready(tick) ? "ready" : "staggered";
    c.draw->AddText(c(14.0f, 10.0f), body, words);
}

void timeline(const ModuleDemo::Canvas& c, const Demo& d, u32 buffer, u32 tick) {
    const f32 left = 74.0f, wide = 5.0f, cursor = left + (c.size.x - left) * 0.52f;
    const auto x = [&](u32 t) { return cursor + (static_cast<f32>(t) - static_cast<f32>(tick)) * wide; };
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text), dim = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const f32 kMove = 12.0f, kFirst = 56.0f, kRow = 26.0f, kPresses = kFirst + kRow * 2.0f + 4.0f;
    c.draw->PushClipRect(c(left, 0.0f), c(c.size.x, c.size.y), true);
    for (const Past& p : d.moves) {
        const u32 cut = p.end ? p.end : p.start + p.timing.total();
        const u32 edge[] = {p.start, p.start + p.timing.windup, p.start + p.timing.windup + p.timing.active, p.start + p.timing.total()};
        const ImU32 color[] = {kWindup, kActive, kRecovery};
        for (u32 i = 0; i < 3; ++i)
            if (edge[i] < std::min(edge[i + 1], cut)) c.draw->AddRectFilled(c(x(edge[i]), kMove), c(x(std::min(edge[i + 1], cut)) - 1.0f, kMove + 26.0f), color[i], 2.0f);
        c.draw->PushClipRect(c(x(p.start), 0.0f), c(x(cut), c.size.y), true);
        c.draw->AddText(c(x(p.start) + 5.0f, kMove + 5.0f), IM_COL32(16, 18, 22, 255), d.files.table[p.move].title.c_str());
        c.draw->PopClipRect();
        for (const u32 hit : p.hits) c.draw->AddCircleFilled(c(x(hit) + wide * 0.5f, kMove + 32.0f), 4.0f, kActive);
        // When its follow-ups may start, per button. One that waits for a hit is only an outline
        Fighter then;
        then.move = p.move;
        then.start = p.start;
        then.speed = d.fighter.speed;
        if (p.end || p.move != d.fighter.move) continue;
        for (u32 m = 0; m < d.files.book.count; ++m) {
            const Move& next = d.files.book.move[m];
            for (u32 a = 0; a < next.afterCount; ++a) {
                if (next.after[a].move != p.move) continue;
                const Window w = window(then, d.files.book, next.after[a]);
                const f32 y = kFirst + kRow * static_cast<f32>(next.button - 1);
                const ImVec2 from = c(x(p.start + w.from), y), to = c(x(p.start + w.until + 1), y + 20.0f);
                const bool open = !next.after[a].onHit || d.fighter.victims;
                if (open) c.draw->AddRectFilled(from, to, kWindow, 3.0f);
                c.draw->AddRect(from, to, kWindow, 3.0f);
                c.draw->AddText(ImVec2(from.x + 5.0f, from.y + 2.0f), open ? IM_COL32(16, 18, 22, 255) : text, d.files.table[m].title.c_str());
            }
        }
    }
    for (const Press& p : d.presses) { // a dot, and a line for as long as it was or will be remembered
        const u32 end = p.end ? p.end : p.tick + buffer;
        c.draw->AddLine(c(x(p.tick) + wide * 0.5f, kPresses + 10.0f), c(x(end) + wide * 0.5f, kPresses + 10.0f), p.end ? dim : ImGui::GetColorU32(mkkit::accent()), 3.0f);
        c.draw->AddCircleFilled(c(x(p.tick) + wide * 0.5f, kPresses + 10.0f), 9.0f, p.end ? dim : ImGui::GetColorU32(mkkit::accent()));
        const char number[] = {static_cast<char>('0' + p.button), 0};
        const ImVec2 size = ImGui::CalcTextSize(number);
        c.draw->AddText(c(x(p.tick) + wide * 0.5f - size.x * 0.5f, kPresses + 10.0f - size.y * 0.5f), p.end ? IM_COL32(16, 18, 22, 255) : IM_COL32_WHITE, number);
    }
    c.draw->AddLine(c(cursor, 4.0f), c(cursor, c.size.y - 4.0f), text, 1.5f);
    c.draw->PopClipRect();
    c.draw->AddText(c(10.0f, kMove + 5.0f), dim, "Move");
    c.draw->AddText(c(10.0f, kFirst + 2.0f), dim, "Button 1");
    c.draw->AddText(c(10.0f, kFirst + kRow + 2.0f), dim, "Button 2");
    c.draw->AddText(c(10.0f, kPresses + 2.0f), dim, "Pressed");
}

} // namespace

MEALKIT_MODULE_DEMO(combo_demo, "combo", "Chain five moves and see when each press counts") {
    static ModuleDemo demo = ModuleDemo::atGameRate();
    static Demo d;
    static bool inReach = true;
    static f32 attackSpeed = 1.0f, bufferSeconds = 0.25f;
    const u32 buffer = mealkit::Ticks::seconds(bufferSeconds).value;

    const auto tell = [&](const Changes& changes, u32 tick) {
        for (const Change& c : changes) {
            const char* title = d.files.table[c.move].title.c_str();
            switch (c.what) {
            case What::Started:
                demo.event("%s: started", title);
                d.moves.push_back({c.move, tick, 0, timing(d.fighter, d.files.book), {}});
                if (!d.presses.empty() && !d.presses.back().end) d.presses.back().end = tick;
                break;
            case What::Active: demo.event("%s: active", title); break;
            case What::Ended:
                if (!d.moves.empty()) d.moves.back().end = tick;
                break;
            case What::Finished: demo.event("%s: the chain is finished", title); break;
            case What::Dropped: demo.event("%s: the chain is dropped", title); break;
            }
        }
    };
    const auto pressed = [&](u32 button) {
        if (!d.presses.empty() && !d.presses.back().end) d.presses.back().end = demo.tick(); // the newer one replaces it
        press(d.fighter, button, demo.tick() + 1);
        d.presses.push_back({button, demo.tick() + 1, 0});
    };

    const u32 steps = demo.begin(window, "Attack chains from a file. What a press starts depends on the move before it and on when it comes; one that comes a little early is remembered.");
    if (demo.restarted()) {
        d = {};
        std::vector<std::string> errors;
        load(d.files, {{"combo/demo.combo", kMoves}}, errors);
        for (const std::string& e : errors) demo.event("%s", e.c_str());
    }
    setAttackSpeed(d.fighter, attackSpeed);
    for (u32 i = 0; i < steps; ++i) {
        const u32 tick = demo.nextTick();
        tell(step(d.fighter, d.files.book, buffer, tick), tick);
        if (!d.presses.empty() && !d.presses.back().end && !d.fighter.button) d.presses.back().end = tick;
        if (inReach && hitActive(d.fighter, d.files.book, tick) && tryHit(d.fighter, d.files.book, 0, tick)) {
            const f32 damage = d.files.book.move[d.fighter.move].damage;
            d.health = d.health > damage ? d.health - damage : kDummyHealth; // a new dummy
            d.struck = tick;
            d.moves.back().hits.push_back(tick);
            demo.event("%s: hit for %.0f", d.files.table[d.fighter.move].title.c_str(), static_cast<double>(damage));
        }
        if (d.moves.size() > 12) d.moves.erase(d.moves.begin());
        if (d.presses.size() > 24) d.presses.erase(d.presses.begin());
    }

    demo.beginMain();
    demo.section("Fight");
    const ModuleDemo::Canvas stage = ModuleDemo::canvas("##stage", 0.0f, 140.0f);
    swordsman(stage, d, inReach, demo.tick());
    ModuleDemo::endCanvas(stage);
    demo.section("Timeline");
    const ModuleDemo::Canvas time = ModuleDemo::canvas("##time", 0.0f, 140.0f);
    timeline(time, d, buffer, demo.tick());
    ModuleDemo::endCanvas(time);
    const auto legend = [](ImU32 color, const char* words) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const f32 size = ImGui::GetTextLineHeight();
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(at.x, at.y + 2.0f), ImVec2(at.x + size - 4.0f, at.y + size - 2.0f), color, 2.0f);
        ImGui::Dummy(ImVec2(size, size));
        ImGui::SameLine(0.0f, 2.0f);
        ImGui::TextDisabled("%s", words);
    };
    legend(kWindup, "windup");
    ImGui::SameLine(0.0f, 14.0f);
    legend(kActive, "hits");
    ImGui::SameLine(0.0f, 14.0f);
    legend(kRecovery, "recovery");
    ImGui::SameLine(0.0f, 14.0f);
    legend(kWindow, "a press goes on");
    demo.endMain();

    demo.beginSide();
    demo.section("Do something");
    if (demo.button("Button 1", -FLT_MIN)) pressed(1);
    if (demo.button("Button 2", -FLT_MIN)) pressed(2);
    if (demo.button("Get staggered", -FLT_MIN)) {
        tell(interrupt(d.fighter, d.files.book, mealkit::Ticks::seconds(0.5f).value, demo.tick()), demo.tick());
        if (!d.presses.empty() && !d.presses.back().end) d.presses.back().end = demo.tick();
        demo.event("staggered for half a second");
    }
    mkkit::checkbox("The dummy is in reach", &inReach);
    demo.section("Settings");
    ImGui::PushItemWidth(-FLT_MIN);
    ImGui::SliderFloat("##speed", &attackSpeed, 0.5f, 3.0f, "attack speed %.1f");
    ImGui::SliderFloat("##buffer", &bufferSeconds, 0.0f, 0.6f, "a press is kept %.2f s");
    ImGui::PopItemWidth();
    demo.endSide();

    demo.lookFor({{"Press button 1 three times, each a little early", "The press waits on the timeline until the green window opens, then the next move starts on that tick."},
                  {"Press button 2 during the slash", "The kick cancels it, because it hit. With the dummy out of reach its window stays an outline."},
                  {"Press once and wait", "The chain is dropped at the end of the recovery; the next press opens a new one."},
                  {"Change the attack speed during a move", "The move keeps the speed it started with; the next one has the new speed, windows included."}});
    demo.events();
    demo.code("MEALKIT_FIELD(combo::Fighter, fighter, {}, \"Attack chain\");       // in Pawn\n"
              "\n"
              "if (command.attack) combo::press(pawn.fighter, 1, tick);          // once each time the button goes down\n"
              "for (const combo::Change& c : combo::step(pawn.fighter, moves.book, buffer, tick)) onCombo(id, c);\n"
              "if (combo::hitActive(pawn.fighter, moves.book, tick))\n"
              "    for (const u32 slot : inFrontOf(pawn))                        // the game's own query\n"
              "        if (combo::tryHit(pawn.fighter, moves.book, slot, tick)) damage(slot, moves.book.move[pawn.fighter.move].damage);");
}
