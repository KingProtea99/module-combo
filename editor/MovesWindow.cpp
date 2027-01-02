// The Moves window: every move of assets/combo/*.combo as a bar on a timeline. Drag where its windup, hits and recovery end and when a
// follow-up may start; the file changes when the mouse lets go. Try the chain with the buttons above, by the module's own rules.
#include "combo/editor/MoveText.h"
#include "combo/sim/ComboFiles.h"
#include "combo/sim/ComboSystem.h"

#include "mealkit/editor/ModuleDemo.h"
#include "mealkit/platform/Paths.h"

#include <mkkit/UndoStack.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

using mealkit::f32;
using mealkit::f64;
using mealkit::u32;
using namespace combo;
using mealkit::editor::ModuleDemo;

constexpr ImU32 kWindup = IM_COL32(214, 164, 72, 255), kActive = IM_COL32(222, 84, 72, 255), kRecovery = IM_COL32(84, 112, 150, 255), kWindow = IM_COL32(88, 176, 120, 255);
constexpr ImU32 kInk = IM_COL32(16, 18, 22, 255);
constexpr f32 kSnap = 0.01f; // seconds

enum class Grip { None, Windup, Active, Recovery, From, Until, Both };
struct Drag {
    Grip grip = Grip::None;
    std::string move; // the one whose text changes
    u32 slot = 0;     // of its after[]
    std::string earlier;
    f32 offset = 0.0f; // seconds between the mouse and the edge
};

struct State {
    std::vector<edit::File> files; // the project's own; what other modules bring isn't changed here
    std::vector<std::string> onDisk;
    Files book;
    std::vector<std::string> problems;
    mkkit::UndoStack<std::vector<edit::File>> undo;
    bool changed = false; // since the files were written
    f64 look = 0.0;       // seconds until the files are compared again
    std::string selected;
    std::string rename;
    std::string renameOf;
    Drag drag;
    f32 zoom = 1.0f, scroll = 0.0f;
    // Trying it
    Fighter fighter;
    bool landed = true;
    f64 rest = 0.0;
    u32 tick = 1;
};

f32 seconds(u32 ticks) { return static_cast<f32>(ticks) / static_cast<f32>(mealkit::reflect::tickRate()); }

void parse(State& s) {
    std::vector<mealkit::systems::SourceFile> sources;
    for (const edit::File& f : s.files) sources.push_back({f.asset, f.text});
    s.problems.clear();
    load(s.book, sources, s.problems);
    s.fighter = {};
}

void read(State& s, bool force) {
    std::vector<edit::File> now;
    for (const mealkit::AssetFile& f : mealkit::listAssetFiles("combo", ".combo")) {
        if (f.asset.starts_with("modules/")) continue;
        now.push_back({f.asset, f.path, {}});
        mealkit::readTextFile(f.path, now.back().text);
    }
    bool same = now.size() == s.onDisk.size();
    for (size_t i = 0; same && i < now.size(); ++i) same = now[i].text == s.onDisk[i] && now[i].path == s.files[i].path;
    if (same && !force) return;
    s.onDisk.clear();
    for (const edit::File& f : now) s.onDisk.push_back(f.text);
    s.files = now;
    s.undo.reset(std::move(now));
    s.changed = false;
    s.drag = {};
    parse(s);
}

void write(State& s, std::string& status) {
    for (size_t i = 0; i < s.files.size(); ++i) {
        if (s.files[i].text == s.onDisk[i]) continue;
        if (mealkit::writeTextFile(s.files[i].path, s.files[i].text)) s.onDisk[i] = s.files[i].text;
        else status = "Couldn't write " + s.files[i].path;
    }
    s.changed = false;
}

void touched(State& s) {
    s.changed = true;
    s.undo.mark();
    parse(s);
}
void set(State& s, const std::string& move, const std::string& key, const std::string& value) {
    for (edit::File& f : s.files)
        if (edit::set(f.text, move, key, value)) break;
    touched(s);
}
// Seconds as they are written. The game counts in ticks, so what it plays (and the bars show) is the nearest tick
f32 written(const State& s, const std::string& move, const char* key) {
    f32 v = 0.0f;
    for (const edit::File& f : s.files)
        if (const std::string text = edit::get(f.text, move, key); !text.empty()) mealkit::text::parseNumber(text, v);
    return v;
}
std::string slotKey(u32 slot, const char* field) { return "after[" + std::to_string(slot) + "]." + field; }

struct Times { // of a move, in seconds
    f32 hit = 0.0f, over = 0.0f, end = 0.0f;
};
Times times(const MoveRow& r) { return {seconds(r.windup.value), seconds(r.windup.value + r.active.value), seconds(r.windup.value + r.active.value + r.recovery.value)}; }

// After a move became shorter: no window of a follow-up may be left behind its end
void fit(State& s, const std::string& move) {
    const u32 m = s.book.table.find(move);
    if (m == mealkit::kNoRow) return;
    const MoveRow row = s.book.table[m];
    const u32 total = row.windup.value + row.active.value + row.recovery.value;
    const mealkit::sim::Table<MoveRow> table = s.book.table;
    for (u32 i = 0; i < table.size(); ++i)
        for (u32 a = 0; a < kMaxAfter; ++a) {
            const AfterRow& after = table[i].after[a];
            if (after.move != move) continue;
            if (after.until.value >= total) set(s, table.id(i), slotKey(a, "until"), "");
            if (after.from.value > total) set(s, table.id(i), slotKey(a, "from"), edit::number(seconds(total)));
        }
}

void setTime(State& s, const Drag& d, f32 at) {
    const u32 i = s.book.table.find(d.move), e = s.book.table.find(d.earlier);
    if (i == mealkit::kNoRow || e == mealkit::kNoRow) return;
    const Times t = times(s.book.table[e]);
    const auto length = [&](const char* field, f32 from) {
        set(s, d.move, field, edit::number(std::clamp(std::round((at - from) / kSnap) * kSnap, 0.0f, 60.0f))); // const-ok: the longest phase
    };
    const auto border = [&](f32 v, f32 pixels) { // the ends of the move's parts catch it
        for (const f32 edge : {t.hit, t.over, t.end})
            if (std::fabs(v - edge) < pixels) return edge;
        return std::clamp(std::round(v / kSnap) * kSnap, 0.0f, t.end);
    };
    const AfterRow after = s.book.table[i].after[d.slot];
    const f32 from = after.from.value ? seconds(after.from.value) : t.over, until = after.until.value ? seconds(after.until.value) : t.end;
    const f32 least = std::max(kSnap * 2.0f, seconds(1)); // 0 in the file means "once the hits are over"
    const auto write = [&](f32 a, f32 b) {
        const auto words = [&](f32 v) { return edit::number(std::max(std::round(v / kSnap) * kSnap, least)); };
        set(s, d.move, slotKey(d.slot, "from"), a == t.over ? "" : words(a));
        set(s, d.move, slotKey(d.slot, "until"), b >= t.end ? "" : words(b));
    };
    switch (d.grip) {
    case Grip::None: break;
    case Grip::Windup: length("windup", 0.0f); break;
    case Grip::Active: length("active", t.hit); break;
    case Grip::Recovery: length("recovery", t.over); break;
    case Grip::From: write(std::min(border(at, kSnap * 1.5f), until), until); break;
    case Grip::Until: write(from, std::max(border(at, kSnap * 1.5f), from)); break;
    case Grip::Both: {
        const f32 a = std::clamp(border(at, kSnap * 1.5f), least, std::max(t.end - (until - from), least));
        write(a, a + (until - from));
        break;
    }
    }
}

std::string freeName(const State& s, const std::string& like) {
    for (u32 n = 1;; ++n)
        if (const std::string name = like + (n > 1 || like == "move" ? std::to_string(n) : std::string()); s.book.table.find(name) == mealkit::kNoRow) return name;
}

// The button no other move has at that place in a chain ("": at its start)
u32 freeButton(const State& s, const std::string& earlier) {
    for (u32 b = 1; b <= kButtons; ++b) {
        bool taken = false;
        for (u32 i = 0; i < s.book.table.size(); ++i) {
            const MoveRow& r = s.book.table[i];
            bool follows = false, opener = true;
            for (u32 a = 0; a < kMaxAfter; ++a) follows = follows || (!earlier.empty() && r.after[a].move == earlier), opener = opener && r.after[a].move.empty();
            taken = taken || (r.button == b && (earlier.empty() ? opener : follows));
        }
        if (!taken) return b;
    }
    return 1;
}

void addMove(State& s, const std::string& earlier) {
    if (s.files.empty()) return;
    edit::File* file = &s.files.back();
    for (edit::File& f : s.files) // beside the one it follows
        if (f.text.find("move " + (earlier.empty() ? s.selected : earlier)) != std::string::npos) file = &f;
    const std::string name = freeName(s, "move");
    edit::add(file->text, name, {{"button", std::to_string(freeButton(s, earlier))}, {"after[0].move", earlier}, {"windup", "0.2"}, {"active", "0.1"}, {"recovery", "0.4"}, {"damage", "10"}});
    s.selected = name;
    touched(s);
}

void step(State& s, const mealkit::game::ModuleWindowContext& window) {
    s.rest += std::min(window.dt, 0.1) * mealkit::reflect::tickRate();
    const u32 buffer = Tuning{}.buffer.value;
    for (; s.rest >= 1.0; s.rest -= 1.0) {
        ++s.tick;
        combo::step(s.fighter, s.book.book, buffer, s.tick);
        if (s.landed && hitActive(s.fighter, s.book.book, s.tick)) tryHit(s.fighter, s.book.book, 0, s.tick);
    }
}

// The list of moves with their bars
void lanes(State& s) {
    const mealkit::sim::Table<MoveRow> table = s.book.table; // a drag reads the moves again
    const f32 em = ImGui::GetFontSize(), gutter = em * 11.0f, bar = em * 1.7f, sub = em * 1.35f;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const f32 width = std::max(ImGui::GetContentRegionAvail().x - gutter - em, em * 8.0f);
    f32 longest = 0.2f;
    for (u32 i = 0; i < table.size(); ++i) longest = std::max(longest, times(table[i]).end);
    static f32 shown = 1.0f; // seconds on the screen; stands still while something is dragged
    if (s.drag.grip == Grip::None) shown = longest * 1.12f / s.zoom;
    const f32 left = origin.x + gutter, scale = width / shown;
    const auto x = [&](f32 t) { return left + (t - s.scroll) * scale; };
    const ImGuiIO& io = ImGui::GetIO();
    const f32 mouse = (io.MousePos.x - left) / scale + s.scroll;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 dim = ImGui::GetColorU32(ImGuiCol_TextDisabled), text = ImGui::GetColorU32(ImGuiCol_Text), line = ImGui::GetColorU32(ImGuiCol_Border);

    // Seconds
    f32 every = 1.0f;
    for (const f32 e : {2.0f, 1.0f, 0.5f, 0.25f, 0.1f, 0.05f, 0.02f})
        if (e * scale > em * 3.0f) every = e;
    const f32 top = origin.y + em * 1.4f;
    ImGui::Dummy(ImVec2(0.0f, em * 1.4f));
    f32 height = 0.0f;
    const auto followers = [&](u32 move) {
        std::vector<std::pair<u32, u32>> out;
        for (u32 i = 0; i < table.size(); ++i)
            for (u32 a = 0; a < kMaxAfter; ++a)
                if (table[i].after[a].move == table.id(move)) out.emplace_back(i, a);
        return out;
    };
    const auto rowHeight = [&](size_t below) { return std::max(bar + sub * static_cast<f32>(below) + em * 0.9f, em * 3.2f); };
    for (u32 i = 0; i < table.size(); ++i) height += rowHeight(followers(i).size());
    draw->PushClipRect(ImVec2(left, origin.y), ImVec2(left + width, top + height), true);
    for (f32 t = std::floor(s.scroll / every) * every; t < s.scroll + shown; t += every) {
        if (t < 0.0f) continue;
        draw->AddLine(ImVec2(x(t), top - 4.0f), ImVec2(x(t), top + height), ImGui::GetColorU32(ImGuiCol_Border, 0.6f));
        draw->AddText(ImVec2(x(t) + 3.0f, origin.y), dim, (edit::number(t) + " s").c_str());
    }
    draw->PopClipRect();

    for (u32 i = 0; i < table.size(); ++i) {
        const std::string name = table.id(i);
        const MoveRow& row = table[i];
        const Times t = times(row);
        const auto next = followers(i);
        const f32 y = ImGui::GetCursorScreenPos().y, tall = rowHeight(next.size()) - ImGui::GetStyle().ItemSpacing.y;
        const bool selected = s.selected == name, running = moving(s.fighter, s.book.book) && s.fighter.move == i;
        ImGui::PushID(name.c_str());
        if (selected) draw->AddRectFilled(ImVec2(origin.x, y - 3.0f), ImVec2(left + width, y + tall), ImGui::GetColorU32(ImGuiCol_Header, 0.55f), 4.0f);

        // Name, button, and what goes on from here
        ImGui::SetCursorScreenPos(ImVec2(origin.x, y));
        if (ImGui::InvisibleButton("##name", ImVec2(gutter - em * 2.2f, std::max(tall, 1.0f)))) s.selected = name;
        draw->PushClipRect(ImVec2(origin.x, y), ImVec2(left - em * 2.0f, y + tall), true);
        draw->AddText(ImVec2(origin.x + 6.0f, y + 2.0f), running ? ImGui::GetColorU32(mkkit::accentHover()) : text, (row.title.empty() ? name : row.title).c_str());
        bool opener = true;
        for (u32 a = 0; a < kMaxAfter; ++a) opener = opener && row.after[a].move.empty();
        draw->AddText(ImVec2(origin.x + 6.0f, y + 2.0f + em * 1.15f), dim, ("button " + std::to_string(row.button) + (opener ? ", first" : "")).c_str());
        draw->PopClipRect();
        ImGui::SetCursorScreenPos(ImVec2(left - em * 2.0f, y));
        if (ImGui::SmallButton("+")) ImGui::OpenPopup("##next");
        ImGui::SetItemTooltip("What can follow this move");
        if (ImGui::BeginPopup("##next")) {
            if (ImGui::MenuItem("A new move")) addMove(s, name);
            ImGui::Separator();
            for (u32 o = 0; o < table.size(); ++o) {
                u32 slot = kMaxAfter;
                bool already = false;
                for (u32 a = kMaxAfter; a-- > 0;) {
                    if (table[o].after[a].move.empty()) slot = a;
                    already = already || table[o].after[a].move == name;
                }
                if (ImGui::MenuItem((table[o].title.empty() ? table.id(o) : table[o].title).c_str(), nullptr, already, !already && slot < kMaxAfter)) set(s, table.id(o), slotKey(slot, "move"), name);
            }
            ImGui::EndPopup();
        }

        // Its bars
        ImGui::SetCursorScreenPos(ImVec2(left, y));
        ImGui::InvisibleButton("##lane", ImVec2(width, std::max(tall, 1.0f)));
        const bool hovered = ImGui::IsItemHovered(), grabbed = ImGui::IsItemActivated();
        Drag near;
        std::string pick = name;
        f32 closest = em * 0.55f; // pixels
        const auto grip = [&](Grip g, f32 at, const std::string& move, u32 slot) {
            if (const f32 away = std::fabs(io.MousePos.x - x(at)); away < closest) closest = away, near = {g, move, slot, name, mouse - at};
        };
        if (io.MousePos.y < y + bar) {
            grip(Grip::Recovery, t.end, name, 0);
            grip(Grip::Windup, t.hit, name, 0);
            if (row.active.value || t.hit == 0.0f) grip(Grip::Active, t.over, name, 0);
            else if (mouse > t.hit) near = near.grip == Grip::Windup ? Drag{Grip::Active, name, 0, name, mouse - t.over} : near; // no hits yet: pull them out to the right
        }
        draw->PushClipRect(ImVec2(left, y - 2.0f), ImVec2(left + width, y + tall + 2.0f), true);
        const f32 edges[] = {0.0f, t.hit, t.over, t.end};
        const ImU32 colors[] = {kWindup, kActive, kRecovery};
        for (u32 p = 0; p < 3; ++p)
            if (edges[p] < edges[p + 1]) draw->AddRectFilled(ImVec2(x(edges[p]), y), ImVec2(x(edges[p + 1]) - 1.0f, y + bar - 3.0f), colors[p], 3.0f);
        const char* const parts[] = {"windup", "active", "recovery"};
        for (u32 p = 0; p < 3; ++p) {
            const std::string words = edit::number(written(s, name, parts[p]));
            if (ImGui::CalcTextSize(words.c_str()).x + 10.0f < x(edges[p + 1]) - x(edges[p])) draw->AddText(ImVec2(x(edges[p]) + 5.0f, y + (bar - 3.0f - em) * 0.5f), kInk, words.c_str());
        }
        for (size_t n = 0; n < next.size(); ++n) {
            const auto [who, slot] = next[n];
            const MoveRow& f = table[who];
            const AfterRow& after = f.after[slot];
            const f32 from = after.from.value ? seconds(after.from.value) : t.over, until = after.until.value ? seconds(after.until.value) : t.end;
            const f32 at = y + bar + sub * static_cast<f32>(n);
            const ImVec2 a(x(from), at), b(std::max(x(until), x(from) + 3.0f), at + sub - 3.0f);
            if (!after.onHit) draw->AddRectFilled(a, b, kWindow, 3.0f);
            draw->AddRect(a, b, kWindow, 3.0f, 0, 1.5f);
            const std::string words = std::to_string(f.button) + "  " + (f.title.empty() ? table.id(who) : f.title) + (after.onHit ? " (after a hit)" : "");
            const bool inside = ImGui::CalcTextSize(words.c_str()).x + 10.0f < b.x - a.x;
            draw->AddText(ImVec2(inside ? a.x + 5.0f : b.x + 5.0f, at + (sub - 3.0f - em) * 0.5f), inside && !after.onHit ? kInk : text, words.c_str());
            if (io.MousePos.y >= at && io.MousePos.y < at + sub) {
                if (mouse > from && mouse < until) near = {Grip::Both, table.id(who), slot, name, mouse - from};
                grip(Grip::From, from, table.id(who), slot);
                grip(Grip::Until, until, table.id(who), slot);
                pick = table.id(who);
            }
        }
        if (running) { // where it is now, and the press that waits
            const f32 now = seconds(s.tick - s.fighter.start);
            draw->AddLine(ImVec2(x(now), y - 2.0f), ImVec2(x(now), y + tall), text, 2.0f);
            if (s.fighter.button) draw->AddText(ImVec2(x(now) + 5.0f, y + bar), ImGui::GetColorU32(mkkit::accentHover()), ("pressed " + std::to_string(s.fighter.button)).c_str());
        }
        draw->PopClipRect();
        if (grabbed) s.selected = pick, s.drag = near;
        if (hovered && s.drag.grip == Grip::None && near.grip != Grip::None) ImGui::SetMouseCursor(near.grip == Grip::Both ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_ResizeEW);
        if (hovered && s.drag.grip == Grip::None && near.grip != Grip::None && near.grip != Grip::Both) {
            const char* what[] = {"", "The hits begin", "The hits are over", "The move is over", "It may follow from here", "It may follow until here", ""};
            ImGui::SetTooltip("%s", what[static_cast<int>(near.grip)]);
        }
        ImGui::SetCursorScreenPos(ImVec2(origin.x, y + tall + ImGui::GetStyle().ItemSpacing.y));
        draw->AddLine(ImVec2(origin.x, y + tall + 1.0f), ImVec2(left + width, y + tall + 1.0f), line);
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        ImGui::SetCursorScreenPos(ImVec2(origin.x, y + tall + ImGui::GetStyle().ItemSpacing.y));
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(1.0f, 1.0f));

    if (s.drag.grip != Grip::None) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) s.drag = {};
        else if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
            const Drag d = s.drag;
            setTime(s, d, mouse - d.offset);
            if (d.grip == Grip::Windup || d.grip == Grip::Active || d.grip == Grip::Recovery) fit(s, d.move);
            ImGui::SetMouseCursor(d.grip == Grip::Both ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_ResizeEW);
            ImGui::SetTooltip("%s s", edit::number(std::round((mouse - d.offset) / kSnap) * kSnap).c_str());
        }
    }
    if (ImGui::IsWindowHovered() && io.MouseWheel != 0.0f && (io.KeyCtrl || io.KeyShift)) {
        if (io.KeyCtrl) { // around the mouse
            const f32 was = s.zoom;
            s.zoom = std::clamp(s.zoom * (io.MouseWheel > 0.0f ? 1.2f : 1.0f / 1.2f), 1.0f, 12.0f);
            s.scroll = mouse - (mouse - s.scroll) * was / s.zoom;
        } else s.scroll -= io.MouseWheel * shown * 0.1f;
    }
    s.scroll = std::clamp(s.scroll, 0.0f, std::max(0.0f, longest * 1.12f * (1.0f - 1.0f / s.zoom)));
}

bool numberRow(const char* label, f32& v, f32 speed, f32 most, const char* format, const char* tip) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SetItemTooltip("%s", tip);
    ImGui::SameLine(ImGui::GetFontSize() * 7.0f);
    ImGui::SetNextItemWidth(-FLT_MIN);
    return ImGui::DragFloat((std::string("##") + label).c_str(), &v, speed, 0.0f, most, format, ImGuiSliderFlags_AlwaysClamp);
}

bool textRow(const char* label, std::string& v, const char* hint) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(ImGui::GetFontSize() * 7.0f);
    ImGui::SetNextItemWidth(-FLT_MIN);
    char buffer[128];
    std::snprintf(buffer, sizeof(buffer), "%s", v.c_str());
    const bool changed = ImGui::InputTextWithHint((std::string("##") + label).c_str(), hint, buffer, sizeof(buffer));
    if (changed) v = buffer;
    return changed;
}

// The fields of the chosen move
void details(State& s) {
    const u32 i = s.book.table.find(s.selected);
    if (i == mealkit::kNoRow) {
        ImGui::TextDisabled("Choose a move");
        return;
    }
    const std::string name = s.selected;
    MoveRow row = s.book.table[i];
    const MoveRow before = row;
    if (s.renameOf != name) s.rename = s.renameOf = name;
    textRow("Name", s.rename, "");
    const bool entered = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SetItemTooltip("One word. Rows of the flow table that use it have to be changed by hand");
    if (entered) {
        const bool word = !s.rename.empty() && s.rename.find_first_of(" \t#") == std::string::npos;
        if (word && s.book.table.find(s.rename) == mealkit::kNoRow) {
            edit::rename(s.files, name, s.rename);
            s.selected = s.renameOf = s.rename;
            touched(s);
            return;
        }
        s.rename = name;
    }
    if (textRow("Title", row.title, name.c_str())) set(s, name, "title", std::string(mealkit::text::trim(row.title)));
    if (textRow("Animation", row.animation, "the clip to show")) set(s, name, "animation", std::string(mealkit::text::trim(row.animation)));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Button");
    for (u32 b = 1; b <= kButtons; ++b) {
        ImGui::SameLine(b == 1 ? ImGui::GetFontSize() * 7.0f : 0.0f);
        if (mkkit::radioButton(std::to_string(b).c_str(), row.button == b)) set(s, name, "button", std::to_string(b));
    }
    f32 windup = written(s, name, "windup"), active = written(s, name, "active"), recovery = written(s, name, "recovery");
    const auto time = [&](const char* label, const char* key, f32& v, const char* tip) {
        if (!numberRow(label, v, 0.005f, 60.0f, "%.2f s", tip)) return;
        set(s, name, key, edit::number(v));
        fit(s, name);
    };
    time("Windup", "windup", windup, "Before it hits");
    time("Hits for", "active", active, "0: a move that hits nobody");
    time("Recovery", "recovery", recovery, "After its hits");
    if (numberRow("Damage", row.damage, 0.2f, 1.0e6f, "%.0f", "Points, given to each one it hits")) set(s, name, "damage", row.damage > 0.0f ? edit::number(row.damage) : "");
    if (numberRow("Movement", row.moveSpeed, 0.01f, 10.0f, "%.2f x", "Movement speed while it lasts. 1: normal, 0: stands still")) set(s, name, "moveSpeed", row.moveSpeed == 1.0f ? "" : edit::number(row.moveSpeed));

    ImGui::SeparatorText("Follows");
    bool opener = true;
    for (u32 a = 0; a < kMaxAfter; ++a) {
        const AfterRow& after = before.after[a];
        if (after.move.empty()) continue;
        opener = false;
        ImGui::PushID(static_cast<int>(a));
        ImGui::AlignTextToFramePadding();
        const u32 e = s.book.table.find(after.move);
        ImGui::TextUnformatted(e == mealkit::kNoRow || s.book.table[e].title.empty() ? after.move.c_str() : s.book.table[e].title.c_str());
        bool onHit = after.onHit;
        ImGui::SameLine(ImGui::GetFontSize() * 7.0f);
        if (mkkit::checkbox("Only after a hit", &onHit)) set(s, name, slotKey(a, "onHit"), onHit ? "true" : "");
        ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::GetFontSize() * 1.6f);
        if (ImGui::SmallButton("x")) {
            for (edit::File& f : s.files) edit::removeAfter(f.text, name, a);
            touched(s);
        }
        ImGui::SetItemTooltip("It doesn't follow this move any longer");
        ImGui::PopID();
    }
    if (opener) ImGui::TextDisabled("Nothing: it opens a chain");
    ImGui::Spacing();
    if (ImGui::Button("Delete move")) {
        edit::remove(s.files, name);
        s.selected.clear();
        touched(s);
    }
}

} // namespace

MEALKIT_MODULE_WINDOW(combo_moves, "combo", "Moves", "Moves and chains on a timeline: drag when they hit and when the next one may start") {
    static State s;
    s.look -= window.dt;
    if (s.look <= 0.0 && !s.changed) {
        s.look = 1.0;
        read(s, false);
    }
    if (s.files.empty()) {
        mkkit::emptyState("No moves yet. They are written to assets/combo/, where the game reads them.", [&] {
            if (!ModuleDemo::button("Make the first move")) return;
            const std::string folder = std::string(window.projectFolder) + "/assets/combo", path = folder + "/moves.combo";
            std::string text = "# Combo moves (combo module, docs/index.md)\n@format combo 1\n";
            edit::add(text, "slash", {{"title", "Slash"}, {"button", "1"}, {"windup", "0.2"}, {"active", "0.1"}, {"recovery", "0.4"}, {"damage", "10"}});
            if (mealkit::createDirectories(folder) && !mealkit::fileExists(path) && mealkit::writeTextFile(path, text)) window.status = "Made assets/combo/moves.combo", s.selected = "slash";
            else window.status = "Couldn't write " + path;
            s.look = 0.0;
        });
        return;
    }
    step(s, window);
    if (s.book.table.size() && s.book.table.find(s.selected) == mealkit::kNoRow) s.selected = s.book.table.id(0);

    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::GetIO().WantTextInput;
    const auto history = [&](bool back) {
        std::vector<edit::File> files;
        if (!s.undo.step(back, files)) return;
        s.files = std::move(files);
        parse(s);
        write(s, window.status);
    };
    if (ModuleDemo::button("Add move")) addMove(s, "");
    ImGui::SetItemTooltip("One that opens a chain. The + of a row adds one that follows it");
    ImGui::SameLine();
    ImGui::BeginDisabled(!s.undo.canStep(true));
    if (ImGui::Button("Undo") || (focused && s.undo.canStep(true) && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z))) history(true);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!s.undo.canStep(false));
    if (ImGui::Button("Redo") || (focused && s.undo.canStep(false) && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y))) history(false);
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Try it:");
    for (u32 b = 1; b <= kButtons; ++b) {
        bool used = false;
        for (u32 i = 0; i < s.book.table.size(); ++i) used = used || s.book.table[i].button == b;
        if (!used) continue;
        ImGui::SameLine();
        const auto key = static_cast<ImGuiKey>(ImGuiKey_1 + static_cast<int>(b) - 1);
        if (ModuleDemo::button(("Button " + std::to_string(b)).c_str()) || (focused && ImGui::IsKeyPressed(key, false))) press(s.fighter, b, s.tick + 1);
        ImGui::SetItemTooltip("Or the %u key. Press again while the move runs to go on", b);
    }
    ImGui::SameLine();
    mkkit::checkbox("It hits", &s.landed);
    ImGui::SetItemTooltip("Whether somebody stands in the way: some moves may only follow a hit");

    const f32 em = ImGui::GetFontSize(), side = em * 20.0f, below = s.problems.empty() ? 0.0f : ImGui::GetTextLineHeightWithSpacing() * static_cast<f32>(std::min<size_t>(s.problems.size(), 4)) + em * 0.5f;
    const f32 tall = std::max(ImGui::GetContentRegionAvail().y - below, em * 8.0f);
    const bool wide = ImGui::GetContentRegionAvail().x > side * 2.0f;
    if (ImGui::BeginChild("##lanes", ImVec2(wide ? ImGui::GetContentRegionAvail().x - side : 0.0f, wide ? tall : tall * 0.55f), 0, ImGuiWindowFlags_NoScrollWithMouse * (ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift))) lanes(s);
    ImGui::EndChild();
    if (wide) ImGui::SameLine();
    if (ImGui::BeginChild("##details", ImVec2(0.0f, wide ? tall : tall * 0.43f))) details(s);
    ImGui::EndChild();
    if (!s.problems.empty() && ImGui::BeginChild("##problems")) {
        ImGui::PushStyleColor(ImGuiCol_Text, mkkit::warning());
        for (const std::string& p : s.problems) ImGui::TextWrapped("%s", p.c_str());
        ImGui::PopStyleColor();
    }
    if (!s.problems.empty()) ImGui::EndChild();

    // One drag or typed value is one step back, and one write
    const bool busy = ImGui::IsAnyItemActive() || s.drag.grip != Grip::None;
    s.undo.settle(busy, [&] { return s.files; });
    if (s.changed && !busy) write(s, window.status);
}
