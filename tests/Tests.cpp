// Combo module tests: loading and its problems, the exact ticks of phases, windows and remembered presses, hits, interruptions, attack
// speed, hashing and snapshots, the registered system in a composition with flow rows, view values, the example file.
#include "combo/editor/MoveText.h"
#include "combo/sim/Combo.h"
#include "combo/sim/ComboFiles.h"
#include "combo/sim/ComboSystem.h"
#include "combo/view/ComboView.h"

#include "mealkit/core/Composition.h"
#include "mealkit/core/Random.h"
#include "mealkit/core/SystemRegistry.h"
#include "mealkit/platform/Paths.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

static int g_failed = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::printf("%s(%d): FAIL %s\n", __FILE__, __LINE__, #x);                                                  \
            ++g_failed;                                                                                                \
        }                                                                                                              \
    } while (0)

using namespace combo;
namespace sys = mealkit::systems;
using MoveTable = mealkit::sim::Table<MoveRow>;

static_assert(std::is_trivially_copyable_v<Fighter> && std::is_trivially_copyable_v<Combo>);
static_assert(!mealkit::reflect::hasStringField<Combo>());

static const f32 kNaN = std::numeric_limits<f32>::quiet_NaN();
static const f32 kInf = std::numeric_limits<f32>::infinity();

// ---------------------------------------------------------------- Helpers

// Times in ticks, so the tests don't depend on the tick rate
static MoveRow& add(MoveTable& t, const char* name, u32 button, u32 windup, u32 active, u32 recovery, f32 damage = 0.0f) {
    t.ids.push_back(name);
    t.rows.emplace_back();
    MoveRow& row = t.rows.back();
    row.button = button;
    row.windup.value = windup;
    row.active.value = active;
    row.recovery.value = recovery;
    row.damage = damage;
    return row;
}

static void after(MoveRow& row, u32 index, const char* move, u32 from = 0, u32 until = 0, bool onHit = false) {
    row.after[index].move = move;
    row.after[index].from.value = from;
    row.after[index].until.value = until;
    row.after[index].onHit = onHit;
}

// 0 jab (3 + 2 + 5 ticks) -> 1 cross with button 1 on its ticks 6 to 8; 2 upper with button 2 from tick 4, only on a hit
static MoveTable punches() {
    MoveTable t;
    add(t, "jab", 1, 3, 2, 5, 10.0f).moveSpeed = 0.5f;
    after(add(t, "cross", 1, 2, 1, 3, 15.0f), 0, "jab", 6, 8);
    after(add(t, "upper", 2, 1, 2, 4, 20.0f), 0, "jab", 4, 0, true);
    return t;
}

static Book bookOf(const MoveTable& t) {
    Book book;
    std::vector<std::string> errors;
    CHECK(compile(t, book, errors));
    for (const std::string& e : errors) std::printf("%s\n", e.c_str());
    return book;
}

static bool is(const Changes& c, std::initializer_list<Change> expected) {
    if (c.count != expected.size()) return false;
    u32 i = 0;
    for (const Change& e : expected) {
        if (c.change[i].what != e.what || c.change[i].move != e.move) return false;
        ++i;
    }
    return true;
}

static bool mentions(const std::vector<std::string>& errors, const char* text) {
    for (const std::string& e : errors)
        if (e.find(text) != std::string::npos) return true;
    std::printf("no message has: %s\n", text);
    for (const std::string& e : errors) std::printf("  %s\n", e.c_str());
    return false;
}

static u64 hash(const Fighter& f) { return mealkit::reflect::hashOf(f); }

static bool about(f32 a, f32 b) { return std::fabs(a - b) < 0.0005f; }

// ---------------------------------------------------------------- Loading

static void compiling() {
    const Book book = bookOf(punches());
    CHECK(book.count == 3 && book.move[0].afterCount == 0 && book.move[1].afterCount == 1);
    CHECK(book.move[0].moveSpeed == 500 && book.move[1].moveSpeed == 1000 && book.move[2].damage == 20.0f);
    CHECK(!book.move[0].last && book.move[1].last && book.move[2].last);
    CHECK(book.move[1].after[0].from == 6 && book.move[1].after[0].until == 8);
    CHECK(book.move[2].after[0].until == 10 && book.move[2].after[0].onHit); // until its end

    MoveTable plain;
    add(plain, "a", 1, 3, 2, 5);
    after(add(plain, "b", 1, 1, 1, 1), 0, "a");
    CHECK(bookOf(plain).move[1].after[0].from == 5 && bookOf(plain).move[1].after[0].until == 10); // not said: the recovery

    // No moves are no problem
    Book none;
    std::vector<std::string> errors;
    CHECK(compile({}, none, errors) && none.count == 0);

    // Each problem by its message, and the book stays empty
    const auto refused = [](const MoveTable& t, const char* message) {
        Book b;
        std::vector<std::string> said;
        const bool ok = compile(t, b, said);
        return !ok && b.count == 0 && said.size() == 1 && mentions(said, message);
    };
    MoveTable t;
    add(t, "a", 5, 1, 1, 1);
    CHECK(refused(t, "a: button 5, there are 1 to 4"));
    t = {};
    add(t, "a", 1, 0, 0, 0);
    CHECK(refused(t, "a: takes no time"));
    t = {};
    add(t, "a", 1, maxPhase() + 1, 1, 1);
    CHECK(refused(t, "a: windup, active and recovery are at most 60 s each"));
    for (const f32 damage : {-1.0f, kNaN, kInf}) {
        t = {};
        add(t, "a", 1, 1, 1, 1, damage);
        CHECK(refused(t, "a: damage has to be 0 to 1000000"));
    }
    t = {};
    add(t, "a", 1, 1, 0, 1, 5.0f);
    CHECK(refused(t, "a: has damage but no active time"));
    for (const f32 speed : {-1.0f, kNaN, 11.0f}) {
        t = {};
        add(t, "a", 1, 1, 1, 1).moveSpeed = speed;
        CHECK(refused(t, "a: moveSpeed has to be 0 to 10"));
    }
    t = {};
    after(add(t, "a", 1, 1, 1, 1), 1, "nowhere");
    CHECK(refused(t, "a: after[1] is an unknown move 'nowhere'"));
    t = {};
    add(t, "a", 1, 1, 1, 1).after[2].onHit = true;
    CHECK(refused(t, "a: after[2] says when but not which move"));

    const auto window = [&](u32 from, u32 until, bool onHit, const char* message) { // after a move of 3 + 2 + 5 ticks
        MoveTable w;
        add(w, "a", 1, 3, 2, 5);
        after(add(w, "b", 1, 1, 1, 1), 0, "a", from, until, onHit);
        return refused(w, message);
    };
    CHECK(window(13, 0, false, "b: after[0] is about a time after 'a' is over (0.33 s)"));
    CHECK(window(5, 13, false, "b: after[0] is about a time after 'a' is over"));
    CHECK(window(8, 7, false, "b: after[0] never opens: until (0.23 s) is before from (0.27 s)"));
    CHECK(window(1, 3, true, "b: after[0] never opens: it closes before 'a' can hit (0.10 s)"));
    MoveTable edge;
    add(edge, "a", 1, 3, 2, 5);
    after(add(edge, "b", 1, 1, 1, 1), 0, "a", 1, 4, true); // a hit on tick 3 is known on tick 4
    after(add(edge, "c", 2, 1, 1, 1), 0, "a", 12, 12);     // two ticks of rounding: its last tick
    CHECK(bookOf(edge).move[2].after[0].from == 10 && bookOf(edge).move[2].after[0].until == 10);
    t = {};
    add(t, "a", 1, 3, 0, 5);
    after(add(t, "b", 1, 1, 1, 1), 0, "a", 1, 0, true);
    CHECK(refused(t, "b: after[0] never opens: 'a' hits nobody"));

    // Two moves one press could mean
    t = {};
    add(t, "a", 2, 1, 1, 1);
    add(t, "b", 2, 1, 1, 1);
    CHECK(refused(t, "b: opens a chain with button 2, as 'a' does"));
    MoveTable twice = punches();
    after(add(twice, "hook", 1, 1, 1, 1), 1, "jab", 8, 9);
    CHECK(refused(twice, "hook: follows 'jab' with button 1 at the same time as 'cross'"));
    twice.rows[3].after[1].from.value = 9; // one after the other is fine
    CHECK(bookOf(twice).count == 4);
    twice.rows[3].after[1].from.value = 8;
    twice.rows[3].after[1].onHit = true; // a hit opens both
    CHECK(refused(twice, "hook: follows 'jab' with button 1"));

    // Moves that only follow each other
    t = punches();
    after(add(t, "x", 3, 1, 1, 1), 0, "y");
    after(add(t, "y", 3, 1, 1, 1), 0, "x");
    Book b;
    errors.clear();
    CHECK(!compile(t, b, errors) && errors.size() == 2 && mentions(errors, "x: never starts") && mentions(errors, "y: never starts"));

    t = {};
    for (u32 i = 0; i <= kMaxMoves; ++i) add(t, ("m" + std::to_string(i)).c_str(), 1, 1, 1, 1);
    CHECK(refused(t, "combo: 33 moves, at most 32"));
}

static void reading() {
    std::vector<std::string> errors;
    Files files;
    CHECK(load(files, {{"combo/a.combo", "@format combo 1\n\nmove jab\n  title Jab\n  windup 0.1\n  active 0.1\n  recovery 0.2\n  damage 5\n  animation punch\n"},
                       {"combo/b.combo", "@format combo 1\nmove cross\n  button 1\n  active 0.1\n  after[0].move jab\n  after[0].from 0.3\n"}},
               errors));
    CHECK(errors.empty() && files.book.count == 2 && files.table[0].animation == "punch" && std::strcmp(files.name(1), "cross") == 0);
    CHECK(files.book.move[0].windup == 3 && files.book.move[0].recovery == 6 && files.book.move[1].after[0].from == 9); // 30 ticks a second
    const u32 numbering = files.numbering;

    // Renaming, adding and moving a move number them differently, other numbers don't
    CHECK(load(files, {{"a", "@format combo 1\nmove jab\n  active 1\nmove cross\n  button 2\n  active 1\n"}}, errors) && files.numbering == numbering);
    CHECK(load(files, {{"a", "@format combo 1\nmove cross\n  active 1\nmove jab\n  button 2\n  active 1\n"}}, errors) && files.numbering != numbering);

    // Every problem names its file and line, and one of them is enough to leave no moves
    CHECK(!load(files,
                {{"combo/a.combo", "@format combo 1\nmove jab\n  active 0.1\n  speed 3\n\nmove two words\n  button 2\n  active 0.1\n"},
                 {"combo/b.combo", "@format combo 1\nmove jab\n  active 0.1\nmove cross\n  button 3\n  active 0.1\n  after[0].move jabb\n"}},
                errors));
    CHECK(files.book.count == 0 && errors.size() == 4);
    CHECK(mentions(errors, "combo/a.combo(2): jab: ") && mentions(errors, "speed"));
    CHECK(mentions(errors, "combo/a.combo(6): two: a move's name is one word"));
    CHECK(mentions(errors, "combo/b.combo(2): jab: another file has a move with this name"));
    CHECK(mentions(errors, "combo/b.combo(4): cross: after[0] is an unknown move 'jabb'"));
    errors.clear();
    CHECK(!load(files, {{"combo/a.combo", "  button 1\nmoves jab\n"}}, errors) && files.book.count == 0 && mentions(errors, "combo/a.combo(1)") && mentions(errors, "combo/a.combo(2)"));
    errors.clear();
    CHECK(load(files, {{"combo/empty.combo", ""}}, errors) && load(files, {}, errors) && files.book.count == 0);
}

// ---------------------------------------------------------------- Rules

static void phases() {
    const Book book = bookOf(punches());
    for (const u32 start : {0u, 1u, 100u, 0xFFFFFFFAu}) { // the last one passes the end of the tick counter
        Fighter f;
        CHECK(!step(f, book, 0, start) && phase(f, book, start) == Phase::None && moveSpeed(f, book) == 1000);
        CHECK(press(f, 1, start) && is(step(f, book, 0, start), {{What::Started, 0}}));
        CHECK(f.move == 0 && moveSpeed(f, book) == 500 && progress(f, book, start) == 0.0f);
        for (u32 at = 1; at < 10; ++at) {
            const Changes c = step(f, book, 0, start + at);
            CHECK(at == 3 ? is(c, {{What::Active, 0}}) : !c);
            CHECK(!step(f, book, 0, start + at)); // twice on a tick changes nothing
            CHECK(phase(f, book, start + at) == (at < 3 ? Phase::Windup : at < 5 ? Phase::Active : Phase::Recovery));
            CHECK(hitActive(f, book, start + at) == (at == 3 || at == 4)); // start + w .. start + w + a - 1
        }
        CHECK(about(progress(f, book, start + 5), 0.5f));
        CHECK(is(step(f, book, 0, start + 10), {{What::Ended, 0}, {What::Dropped, 0}})); // something follows a jab
        CHECK(!moving(f, book) && f.chainLength == 0 && moveSpeed(f, book) == 1000 && !step(f, book, 0, start + 11));
    }

    // A move without windup hits on the tick it starts; one without active time never does; one that nothing follows finishes
    MoveTable t;
    add(t, "poke", 1, 0, 1, 0);
    add(t, "taunt", 2, 2, 0, 1);
    const Book quick = bookOf(t);
    Fighter f;
    press(f, 1, 5);
    CHECK(is(step(f, quick, 0, 5), {{What::Started, 0}, {What::Active, 0}}) && tryHit(f, quick, 0, 5));
    press(f, 1, 6);
    CHECK(is(step(f, quick, 0, 6), {{What::Ended, 0}, {What::Finished, 0}, {What::Started, 0}, {What::Active, 0}})); // all a step can report
    press(f, 2, 7);
    CHECK(is(step(f, quick, 0, 7), {{What::Ended, 0}, {What::Finished, 0}, {What::Started, 1}}));
    for (u32 tick = 8; tick < 10; ++tick) CHECK(!step(f, quick, 0, tick) && !hitActive(f, quick, tick));
    CHECK(is(step(f, quick, 0, 10), {{What::Ended, 1}, {What::Finished, 1}}));

    CHECK(!press(f, 0, 11) && !press(f, 5, 11) && !press(f, 0xFFFFFFFFu, 11) && f.button == 0);
    press(f, 4, 11); // no move for it
    CHECK(!step(f, quick, 3, 11) && f.button == 4 && !step(f, quick, 3, 14) && f.button == 4 && !step(f, quick, 3, 15) && f.button == 0);
}

// Presses the button on tick 100 + at of a jab that started on tick 100: the tick the follow-up starts on (0: never)
static u32 followed(const Book& book, u32 button, u32 at, u32 buffer, bool hits, u32 expected) {
    Fighter f;
    press(f, 1, 100);
    step(f, book, buffer, 100);
    for (u32 tick = 101; tick <= 110; ++tick) {
        if (tick == 100 + at) press(f, button, tick);
        const Changes c = step(f, book, buffer, tick);
        if (f.move == expected) {
            CHECK(is(c, {{What::Ended, 0}, {What::Started, expected}}) && f.start == tick && f.victims == 0 && f.button == 0 && f.chainLength == 2);
            return tick - 100;
        }
        if (hits) tryHit(f, book, 7, tick);
    }
    return 0;
}

static void windows() {
    const Book book = bookOf(punches());
    // Pressed inside the window (6 to 8): at once. After it: never. Before it: when it opens, if the press is still remembered
    CHECK(followed(book, 1, 6, 0, false, 1) == 6 && followed(book, 1, 8, 0, false, 1) == 8 && followed(book, 1, 9, 0, false, 1) == 0);
    CHECK(followed(book, 1, 5, 0, false, 1) == 0 && followed(book, 1, 5, 1, false, 1) == 6);
    CHECK(followed(book, 1, 2, 4, false, 1) == 6 && followed(book, 1, 2, 3, false, 1) == 0);
    // Only on a hit: the hit of tick 3 counts from tick 4 on
    CHECK(followed(book, 2, 4, 0, true, 2) == 4 && followed(book, 2, 10, 0, true, 2) == 10 && followed(book, 2, 3, 1, true, 2) == 4);
    CHECK(followed(book, 2, 4, 6, false, 2) == 0);

    // A press remembered past the end opens the next chain on the tick the old one is over
    Fighter f;
    press(f, 1, 0);
    step(f, book, 3, 0);
    for (u32 tick = 1; tick < 10; ++tick) {
        if (tick == 9) press(f, 1, tick); // the window closed on 8
        CHECK(step(f, book, 3, tick).count == (tick == 3 ? 1u : 0u));
    }
    CHECK(is(step(f, book, 3, 10), {{What::Ended, 0}, {What::Dropped, 0}, {What::Started, 0}}) && f.start == 10 && f.chainLength == 1);

    // A newer press replaces the older one
    press(f, 1, 12);
    press(f, 2, 12);
    CHECK(f.button == 2);
    press(f, 3, 13);
    CHECK(!step(f, book, 100, 16) || f.move == 0);
    CHECK(f.button == 3 && f.move == 0);

    // A follow-up right at the end of the move before it, and a loop: the chain keeps its last 8 moves and counts them all
    MoveTable t;
    add(t, "start", 1, 1, 1, 1);
    MoveRow& left = add(t, "left", 1, 1, 1, 0);
    after(left, 0, "start", 3, 3);
    after(left, 1, "right", 2, 2);
    after(add(t, "right", 1, 1, 1, 0), 0, "left", 2, 2);
    const Book loop = bookOf(t);
    f = {};
    press(f, 1, 0);
    step(f, loop, 10, 0);
    for (u32 tick = 1; tick <= 3 + 2 * 9; ++tick) {
        press(f, 1, tick);
        step(f, loop, 10, tick);
    }
    CHECK(f.chainLength == 11 && f.move == 2 && f.chain[7] == 2 && f.chain[6] == 1 && f.chain[0] == 1); // the last one started on tick 21
    f.chainLength = 0xFFFFFFFFu; // at its limit it stays there
    press(f, 1, 23);
    step(f, loop, 10, 23);
    CHECK(f.chainLength == 0xFFFFFFFFu && f.chain[7] == 1 && f.chain[6] == 2);
}

static void hits() {
    const Book book = bookOf(punches());
    Fighter f;
    CHECK(!tryHit(f, book, 1, 0));
    press(f, 1, 0);
    step(f, book, 0, 0);
    CHECK(!tryHit(f, book, 1, 2)); // still winding up
    step(f, book, 0, 3);
    CHECK(tryHit(f, book, 1, 3) && !tryHit(f, book, 1, 3) && tryHit(f, book, 63, 3) && !tryHit(f, book, 64, 3) && !tryHit(f, book, 0xFFFFFFFFu, 3));
    step(f, book, 0, 4);
    CHECK(!tryHit(f, book, 1, 4) && tryHit(f, book, 0, 4) && f.victims == ((u64{1} << 63) | 3));
    CHECK(!tryHit(f, book, 2, 5));
    press(f, 1, 6);
    step(f, book, 0, 6);
    step(f, book, 0, 8);
    CHECK(f.move == 1 && tryHit(f, book, 1, 8)); // the next move hits the same one again
}

static void interruptions() {
    const Book book = bookOf(punches());
    Fighter f;
    press(f, 1, 0);
    step(f, book, 20, 0);
    press(f, 1, 1);
    CHECK(is(interrupt(f, book, 5, 3), {{What::Ended, 0}, {What::Dropped, 0}}) && !moving(f, book) && f.button == 0 && !hitActive(f, book, 3));
    press(f, 1, 4);
    CHECK(!step(f, book, 20, 7) && is(step(f, book, 20, 8), {{What::Started, 0}})); // remembered, starts when the stagger is over

    // A shorter one doesn't shorten the wait, a longer one makes it longer; without a move there is nothing to report
    f = {};
    CHECK(!interrupt(f, book, 10, 20) && f.stagger.readyTick == 30);
    interrupt(f, book, 2, 21);
    CHECK(f.stagger.readyTick == 30);
    interrupt(f, book, 10, 25);
    CHECK(f.stagger.readyTick == 35);
    interrupt(f, book, 0xFFFFFFFFu, 26);
    CHECK(f.stagger.readyTick == 0xFFFFFFFFu); // no wrap to a tick that is over
    f = {};
    interrupt(f, book, 0, 5);
    press(f, 1, 5);
    CHECK(step(f, book, 0, 5)); // no stagger: free on the same tick
}

static void attackSpeed() {
    const Book book = bookOf(punches());
    Fighter f;
    setAttackSpeed(f, 2.0f);
    press(f, 1, 0);
    step(f, book, 0, 0);
    Timing t = timing(f, book);
    CHECK(t.windup == 2 && t.active == 1 && t.recovery == 3); // 3 2 5 halved, a half tick rounds up
    setAttackSpeed(f, 0.5f);
    t = timing(f, book);
    CHECK(f.speed == 2000 && t.total() == 6); // the running move keeps its own
    Window w = window(f, book, book.move[1].after[0]); // ticks 6 to 8, 1 to 3 ticks into the recovery of 5 (now 3)
    CHECK(w.from == 3 && w.until == 5);
    press(f, 1, 3);
    step(f, book, 0, 3);
    t = timing(f, book);
    CHECK(f.move == 1 && t.windup == 4 && t.active == 2 && t.recovery == 6);

    const auto set = [&](f32 v) {
        setAttackSpeed(f, v);
        return f.attackSpeed;
    };
    CHECK(set(1.0f) == 1000 && set(0.8f) == 800 && set(1.2345f) == 1235);
    CHECK(set(kNaN) == 1000 && set(0.0f) == 100 && set(-3.0f) == 100 && set(-kInf) == 100 && set(kInf) == 10000 && set(1e30f) == 10000);

    // At every attack speed: each phase that exists keeps a tick, and every window opens inside its move, also one that needs a hit
    MoveTable tight = punches();
    after(add(tight, "last_moment", 3, 1, 1, 1), 0, "jab", 1, 4, true);
    after(add(tight, "at_the_end", 4, 1, 1, 1), 0, "jab", 10, 10);
    const Book all = bookOf(tight);
    bool ok = true;
    for (u32 speed = 100; speed <= 10000; ++speed) {
        f = {};
        f.move = 0;
        f.speed = speed;
        const Timing now = timing(f, all);
        ok = ok && now.windup >= 1 && now.active >= 1 && now.recovery >= 1;
        for (u32 m = 1; m < all.count; ++m) {
            const Window v = window(f, all, all.move[m].after[0]);
            ok = ok && v.from >= 1 && v.from <= v.until && v.until <= now.total();
            if (all.move[m].after[0].onHit) ok = ok && v.until >= now.windup + 1;
        }
        ok = ok && window(f, all, all.move[4].after[0]).from == now.total();
    }
    CHECK(ok);
}

// Presses, hits, attack speeds and interruptions from a seed
static u64 play(mealkit::Pcg32& r, const Book& book, u32 from, u32 to, Fighter& f) {
    for (u32 tick = from; tick < to; ++tick) {
        const u32 roll = r.next() % 100;
        if (roll < 40) press(f, 1 + r.next() % 2, tick);
        if (roll == 40) interrupt(f, book, r.next() % 8, tick);
        if (roll == 41) setAttackSpeed(f, static_cast<f32>(r.next() % 30) / 10.0f);
        step(f, book, 4, tick);
        if (hitActive(f, book, tick)) tryHit(f, book, r.next() % 70, tick);
    }
    return hash(f);
}

static void determinism() {
    const Book book = bookOf(punches());
    const auto fromSeed = [&](u64 seed) {
        mealkit::Pcg32 r(seed);
        Fighter f;
        return play(r, book, 0, 1000, f);
    };
    CHECK(fromSeed(7) == fromSeed(7) && fromSeed(7) != fromSeed(8));

    // A snapshot is a copy: it goes on exactly like the original
    mealkit::Pcg32 random(3);
    Fighter f;
    play(random, book, 0, 137, f);
    Fighter copy;
    std::memcpy(static_cast<void*>(&copy), &f, sizeof(f));
    mealkit::Pcg32 same = random;
    for (u32 tick = 137; tick < 500; ++tick) CHECK(play(random, book, tick, tick + 1, f) == play(same, book, tick, tick + 1, copy));

    // A book without the current move (moves were taken away) ends the chain without a word
    f = {};
    press(f, 1, 0);
    step(f, book, 0, 0);
    CHECK(moving(f, book) && !step(f, Book{}, 0, 1) && f.move == kNone && f.chainLength == 0);
}

// ---------------------------------------------------------------- The registered system

// Stand-ins for the systems a fighter usually also has: what the health and effects modules offer to flow rows
MEALKIT_STRUCT(TestHealth) { MEALKIT_FIELD(f32, lost, 0.0f, "Lost"); };
MEALKIT_STRUCT(TestEffects) {
    MEALKIT_FIELD(f32, applied, 0.0f, "Number of the last one");
    MEALKIT_FIELD(f32, speed, 1.0f, "Speed");
};

static bool hurt(sys::Context& c, TestHealth& h, u32 slot, u32, f32 amount) {
    if (!(amount > 0.0f)) return false;
    h.lost += amount;
    c.emit(0, slot);
    return true;
}
static bool apply(sys::Context&, TestEffects& e, u32, u32, f32 amount) {
    e.applied = amount;
    return true;
}
static f32 speedOf(const TestEffects& e, u32) { return e.speed; }

MEALKIT_SYSTEM(test_health, "health") {
    system.component<TestHealth>();
    system.events = {"damaged"};
    system.actions = {"damage"};
    system.onAct<TestHealth, &hurt>();
}
MEALKIT_SYSTEM(test_effects, "effects") {
    system.component<TestEffects>();
    system.actions = {"apply"};
    system.outputs = {"speed"};
    system.onAct<TestEffects, &apply>();
    system.onOutput<TestEffects, &speedOf>();
}

struct Id {
    u32 slot, generation;
};

// The composition and rows of docs/index.md "Designer surface"
static const char* const kCompose = "@format compose 1\n"
                                    "kind Pawn\n"
                                    "  use combo\n"
                                    "    buffer 0.2\n"
                                    "    stagger 0.3\n"
                                    "    speed @effects.speed\n"
                                    "  use health\n"
                                    "  use effects\n"
                                    "order\n"
                                    "  effects\n"
                                    "  combo\n"
                                    "  health\n"
                                    "  flow\n";

static void composed() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mealkit_combo_tests";
    fs::remove_all(dir);
    fs::create_directories(dir / "assets/combo");
    const auto write = [&](const char* text) { std::ofstream(dir / "assets/combo/fists.combo", std::ios::binary) << text; };
    // 30 ticks a second: jab 3 + 3 + 6, kick 3 + 3 + 3 from tick 3 of a jab that hit
    write("@format combo 1\nmove jab\n  windup 0.1\n  active 0.1\n  recovery 0.2\n  damage 12.5\n  moveSpeed 0.5\n"
          "move kick\n  button 2\n  after[0].move jab\n  after[0].from 0.1\n  after[0].onHit true\n  windup 0.1\n  active 0.1\n  recovery 0.1\n  damage 30\n");
    const std::string before = mealkit::projectRoot();
    mealkit::setProjectRoot(dir.string());

    sys::Composition composition;
    std::vector<std::string> errors;
    CHECK(sys::parseComposition(kCompose, "game.compose", composition, errors));
    sys::Runner runner;
    runner.stepByGame({"combo"});
    sys::ComponentStore parts;
    CHECK(runner.setup(composition, {"Pawn"}, parts, errors));
    mealkit::sim::Table<sys::FlowRow> flow;
    const auto row = [&](const char* when, const char* from, const char* run, sys::FlowTarget target, f32 amount, u32 duration) {
        flow.ids.push_back("r" + std::to_string(flow.ids.size()));
        flow.rows.emplace_back();
        sys::FlowRow& r = flow.rows.back();
        r.when = when, r.from = from, r.run = run, r.target = target, r.amount = amount, r.duration.value = duration;
    };
    row("combo.hit", "", "health.damage", sys::FlowTarget::Other, 1.0f, 0);
    row("health.damaged", "", "combo.interrupt", sys::FlowTarget::Self, 1.0f, 0);
    row("combo.landed", "kick", "effects.apply", sys::FlowTarget::Other, 3.0f, 0);
    CHECK(runner.setFlow(flow, errors));
    for (const std::string& e : errors) std::printf("%s\n", e.c_str());
    const Files* files = runner.fileData<Files>("combo");
    CHECK(files && files->book.count == 2);

    // The game's part of a tick, as in docs/index.md: presses, the system, who was hit, then everything else and the rows
    std::string seen; // "combo.started jab" ... of the tick
    const auto tickOf = [&](u32 tick, std::initializer_list<std::pair<u32, f32>> presses, bool inReach) {
        runner.clearEvents();
        for (const auto& [slot, button] : presses) CHECK(runner.act(parts, "Pawn", Id{slot, 1}, "combo", "press", button, tick));
        const u32 slots[] = {0, 1, 2};
        const mealkit::Vec3 points[] = {{}, {}, {}};
        runner.setVisitors("Pawn", slots, points, 3);
        runner.stepSystem(parts, tick, "combo");
        for (u32 slot = 0; slot < 2 && inReach; ++slot)
            if (hitActive(comboOf(parts, "Pawn", slot)->fighter, files->book, tick))
                runner.act(parts, "Pawn", Id{slot, 1}, "combo", "hit", static_cast<f32>(1 - slot), tick);
        runner.step(parts, tick);
        seen.clear();
        for (const sys::Runner::Fired& e : runner.events())
            seen += std::string(e.system->name) + "." + e.system->events[e.event.event] + "#" + std::to_string(e.event.slot) + (e.event.name ? std::string(" ") + e.event.name : "") + "; ";
    };
    for (u32 slot = 0; slot < 3; ++slot) runner.place(parts, "Pawn", slot, 50); // later than tick 0
    const auto lost = [&](u32 slot) { return parts.find<TestHealth>("Pawn", slot, "health")->lost; };
    const auto fighter = [&](u32 slot) -> const Fighter& { return comboOf(parts, "Pawn", slot)->fighter; };

    parts.edit<TestEffects>("Pawn", 0, "effects")->speed = 0.8f;
    tickOf(50, {{0, 1.0f}}, true);
    CHECK(seen == "combo.started#0 jab; " && lost(1) == 0.0f);
    CHECK(about(parts.value("Pawn", 0, "speed", 1.0f), 0.4f) && about(parts.value("Pawn", 1, "speed", 1.0f), 1.0f)); // slowed by both
    tickOf(51, {{1, 1.0f}}, true); // the other one starts a tick later
    tickOf(52, {}, true);
    tickOf(53, {}, true); // start + windup: damage for the other one, and the blow ends its move
    CHECK(seen == "combo.active#0 jab; combo.hit#0 jab; combo.landed#0 jab; health.damaged#1; combo.ended#1 jab; combo.dropped#1 jab; ");
    CHECK(lost(1) == 12.5f && lost(0) == 0.0f && lost(2) == 0.0f && fighter(1).move == kNone && fighter(1).stagger.readyTick == 53 + 9);
    CHECK(about(parts.value("Pawn", 1, "speed", 1.0f), 1.0f));
    for (const sys::Runner::Fired& e : runner.events()) {
        if (std::strcmp(e.system->name, "combo") != 0) continue;
        CHECK(e.event.name == files->name(0)); // points into the files, not at a temporary
        if (e.event.event == 2) CHECK(e.event.other == 1 && e.event.value == 12.5f);
        if (e.event.event == 3) CHECK(e.event.other == 1 && e.event.value == 1.0f);
        if (e.event.event == 0 || e.event.event == 4) CHECK(e.event.other == sys::kNoObject);
    }
    tickOf(54, {{0, 2.0f}}, true); // once per move, and the kick may cancel the jab because it hit
    CHECK(seen == "combo.ended#0 jab; combo.started#0 kick; " && lost(1) == 12.5f);
    tickOf(55, {{1, 1.0f}}, true); // staggered: remembered, but it doesn't start
    CHECK(fighter(1).move == kNone && fighter(1).button == 1);
    tickOf(56, {}, true);
    tickOf(57, {}, true);
    CHECK(lost(1) == 42.5f && parts.find<TestEffects>("Pawn", 1, "effects")->applied == 3.0f); // landed doesn't multiply by the damage
    CHECK(fighter(1).stagger.readyTick == 57 + 9 && fighter(1).button == 0);
    for (u32 tick = 58; tick < 63; ++tick) tickOf(tick, {}, true);
    tickOf(63, {}, true);
    CHECK(seen == "combo.ended#0 kick; combo.finished#0 kick; " && about(parts.value("Pawn", 0, "speed", 1.0f), 0.8f));

    // Both hit on the same tick: both are hurt
    for (u32 tick = 70; tick <= 73; ++tick) tickOf(tick, tick == 70 ? std::initializer_list<std::pair<u32, f32>>{{0, 1.0f}, {1, 1.0f}} : std::initializer_list<std::pair<u32, f32>>{}, true);
    CHECK(lost(0) == 12.5f && lost(1) == 55.0f && fighter(0).move == kNone && fighter(1).move == kNone);

    // A move that misses is dropped at its end; a row's duration is the stagger
    for (u32 tick = 90; tick <= 102; ++tick) tickOf(tick, tick == 90 ? std::initializer_list<std::pair<u32, f32>>{{0, 1.0f}} : std::initializer_list<std::pair<u32, f32>>{}, false);
    CHECK(seen == "combo.ended#0 jab; combo.dropped#0 jab; ");
    flow.rows[1].duration.value = 40;
    CHECK(runner.setFlow(flow, errors));
    for (u32 tick = 110; tick <= 113; ++tick) tickOf(tick, tick == 110 ? std::initializer_list<std::pair<u32, f32>>{{0, 1.0f}} : std::initializer_list<std::pair<u32, f32>>{}, true);
    CHECK(fighter(1).stagger.readyTick == 113 + 40);

    // Amounts that make no sense do nothing
    const auto act = [&](const char* action, f32 amount, u32 tick) { return runner.act(parts, "Pawn", Id{2, 1}, "combo", action, amount, tick); };
    for (const f32 amount : {kNaN, kInf, -kInf, -1.0f, 0.0f, 0.5f, 1.5f, 5.0f, 1e30f}) CHECK(!act("press", amount, 200));
    CHECK(fighter(2).button == 0 && act("press", 1.0f, 200));
    runner.stepSystem(parts, 200, "combo");
    runner.stepSystem(parts, 203, "combo");
    for (const f32 amount : {kNaN, kInf, -1.0f, 0.5f, 64.0f, 1e30f}) CHECK(!act("hit", amount, 203));
    CHECK(fighter(2).victims == 0 && act("hit", 0.0f, 203) && act("hit", 63.0f, 203) && !act("hit", 63.0f, 203));
    CHECK(act("interrupt", kNaN, 204) && !act("interrupt", 1.0f, 204)); // the second one changes nothing
    parts.edit<TestEffects>("Pawn", 2, "effects")->speed = kNaN;
    runner.stepSystem(parts, 205, "combo");
    CHECK(parts.value("Pawn", 2, "speed", 0.0f) == 1.0f);
    parts.edit<TestEffects>("Pawn", 2, "effects")->speed = -5.0f;
    runner.stepSystem(parts, 206, "combo");
    CHECK(parts.value("Pawn", 2, "speed", 1.0f) == 0.0f);

    // Edited during solo play: other times go on with the running move, another numbering ends the chain, a mistake changes nothing
    CHECK(runner.act(parts, "Pawn", Id{2, 1}, "combo", "press", 1.0f, 300));
    runner.stepSystem(parts, 300, "combo");
    write("@format combo 1\nmove jab\n  windup 0.5\n  active 0.1\n  damage 1\nmove kick\n  button 2\n  after[0].move jab\n  windup 0.1\n");
    CHECK(runner.reload(composition, flow, parts, 301, errors));
    files = runner.fileData<Files>("combo");
    runner.stepSystem(parts, 303, "combo");
    CHECK(fighter(2).move == 0 && !hitActive(fighter(2), files->book, 303) && hitActive(fighter(2), files->book, 315));
    write("@format combo 1\nmove jab\n  button 9\n  active 1\n");
    CHECK(!runner.reload(composition, flow, parts, 304, errors) && mentions(errors, "combo/fists.combo(2): jab: button 9"));
    CHECK(runner.fileData<Files>("combo") == files && fighter(2).move == 0);
    errors.clear();
    write("@format combo 1\nmove slap\n  active 1\n");
    flow.rows[2].from = "slap";
    CHECK(runner.reload(composition, flow, parts, 305, errors));
    runner.clearEvents();
    CHECK(runner.act(parts, "Pawn", Id{2, 1}, "combo", "press", 1.0f, 306) && fighter(2).move == kNone);
    runner.stepSystem(parts, 306, "combo");
    CHECK(fighter(2).move == 0 && runner.events().size() == 2 && std::strcmp(runner.events()[0].event.name, "slap") == 0);

    // attackSpeed is an input too, and no files are no moves
    fs::remove(dir / "assets/combo/fists.combo");
    sys::Composition fast;
    CHECK(sys::parseComposition("@format compose 1\nkind Pawn\n  use combo\n    attackSpeed @effects.speed\n  use effects\norder\n  effects\n  combo\n", "game.compose", fast, errors));
    sys::Runner other;
    sys::ComponentStore store;
    CHECK(other.setup(fast, {"Pawn"}, store, errors));
    other.place(store, "Pawn", 0, 0);
    store.edit<TestEffects>("Pawn", 0, "effects")->speed = 1.5f;
    CHECK(other.act(store, "Pawn", Id{0, 1}, "combo", "press", 1.0f, 0));
    other.step(store, 0);
    CHECK(comboOf(store, "Pawn", 0)->fighter.attackSpeed == 1500 && comboOf(store, "Pawn", 0)->fighter.move == kNone && other.events().empty());

    // A wire taken off during solo play leaves nothing behind; a value the game sets itself stays
    sys::Composition both, bare;
    CHECK(sys::parseComposition("@format compose 1\nkind Pawn\n  use combo\n    attackSpeed @effects.speed\n    speed @effects.speed\n  use effects\norder\n  effects\n  combo\n", "game.compose", both, errors));
    CHECK(sys::parseComposition("@format compose 1\nkind Pawn\n  use combo\n  use effects\norder\n  effects\n  combo\n", "game.compose", bare, errors));
    CHECK(other.reload(both, mealkit::sim::Table<sys::FlowRow>{}, store, 1, errors));
    other.step(store, 1);
    other.step(store, 2);
    CHECK(about(store.value("Pawn", 0, "speed", 0.0f), 1.5f) && comboOf(store, "Pawn", 0)->fighter.attackSpeed == 1500);
    CHECK(other.reload(bare, mealkit::sim::Table<sys::FlowRow>{}, store, 3, errors));
    other.step(store, 3);
    CHECK(store.value("Pawn", 0, "speed", 0.0f) == 1.0f && comboOf(store, "Pawn", 0)->fighter.attackSpeed == 1000);
    setAttackSpeed(store.edit<Combo>("Pawn", 0, "combo")->fighter, 2.0f);
    other.step(store, 4);
    CHECK(comboOf(store, "Pawn", 0)->fighter.attackSpeed == 2000);

    mealkit::setProjectRoot(before);
    fs::remove_all(dir);
}

// ---------------------------------------------------------------- View and example

struct FakeStrings {
    std::map<std::string, std::string, std::less<>> lines;
    bool has(std::string_view k) const { return lines.find(k) != lines.end(); }
    const std::string& get(std::string_view k) const { return lines.find(k)->second; }
};

static void view() {
    MoveTable t = punches();
    t.rows[0].title = "Jab";
    t.rows[0].animation = "punch_left";
    const Book book = bookOf(t);
    FakeStrings strings;
    strings.lines["Jab"] = "Translated";
    strings.lines["combo.button2"] = "Heavy";
    ChainVm vm;
    Fighter f;
    fill(vm, f, book, t, 0, strings);
    CHECK(!vm.open && vm.movesCount == 0 && vm.nextCount == 0 && animation(f, book, t, 0).clip.empty());

    press(f, 1, 0);
    step(f, book, 0, 0);
    press(f, 1, 1);
    fill(vm, f, book, t, 1, strings);
    CHECK(vm.open && vm.movesCount == 1 && vm.moves[0].text == "Translated" && vm.moves[0].now && vm.nextCount == 2);
    CHECK(vm.next[0].button == "1" && vm.next[0].text == "cross" && !vm.next[0].ready && !vm.next[0].needsHit && vm.next[0].remembered);
    CHECK(vm.next[1].button == "Heavy" && vm.next[1].text == "upper" && !vm.next[1].ready && vm.next[1].needsHit && !vm.next[1].remembered);
    Fighter missed = f;
    for (u32 tick = 1; tick < 5; ++tick) {
        step(f, book, 0, tick);
        step(missed, book, 0, tick);
        if (tick == 3) tryHit(f, book, 1, tick);
    }
    fill(vm, f, book, t, 4, strings);
    CHECK(vm.nextCount == 2 && vm.next[1].ready && !vm.next[1].needsHit && !vm.next[0].ready);
    fill(vm, missed, book, t, 5, strings); // too late to hit: no upper
    CHECK(vm.nextCount == 1 && vm.next[0].text == "cross");
    fill(vm, missed, book, t, 6, strings);
    CHECK(vm.nextCount == 1 && vm.next[0].ready);
    fill(vm, missed, book, t, 9, strings);
    CHECK(vm.open && vm.nextCount == 0);
    press(missed, 1, 6);
    step(missed, book, 0, 6);
    fill(vm, missed, book, t, 6, strings);
    CHECK(vm.movesCount == 2 && !vm.moves[0].now && vm.moves[1].now && vm.moves[1].text == "cross" && vm.nextCount == 0);

    // The picture is where the ticks are, at any attack speed: the blow (3 ticks into the clip) on the first tick that hits
    CHECK(animation(f, book, t, 3).clip == "punch_left" && about(animation(f, book, t, 3).seconds, 0.1f) && about(animation(f, book, t, 3, 0.5f).seconds, 3.5f / 30.0f));
    CHECK(about(animation(f, book, t, 50).seconds, 10.0f / 30.0f)); // stays at its end
    f.speed = 500;
    CHECK(about(animation(f, book, t, 6).seconds, 0.1f) && about(animation(f, book, t, 3).seconds, 0.05f) && about(animation(f, book, t, 10).seconds, 5.0f / 30.0f));
    CHECK(animation(missed, book, t, 7).clip.empty()); // it has none
}

static void example(const std::string& moduleFolder) {
    std::ifstream in(moduleFolder + "/docs/examples/sword.combo", std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    Files files;
    std::vector<std::string> errors;
    CHECK(load(files, {{"combo/sword.combo", text.str()}}, errors) && files.book.count == 5);
    for (const std::string& e : errors) std::printf("%s\n", e.c_str());

    // slash, back slash, overhead with button 1 alone
    Fighter f;
    std::string chain;
    for (u32 tick = 0; tick < 90; ++tick) {
        if (tick < 40) press(f, 1, tick);
        for (const Change& c : step(f, files.book, 6, tick))
            if (c.what == What::Started || c.what == What::Finished) chain += std::string(c.what == What::Started ? "" : "finished ") + files.name(c.move) + " ";
    }
    CHECK(chain == "slash backslash overhead finished overhead ");

    // The module's own words are there in both languages, and the screen asks for no others
    const auto read = [&](const char* path) {
        std::ifstream file(moduleFolder + path, std::ios::binary);
        std::stringstream s;
        s << file.rdbuf();
        return s.str();
    };
    const std::string en = read("/assets/strings/en.txt"), ko = read("/assets/strings/ko.txt"), ui = read("/assets/ui/combo_chain.ui");
    for (const char* key : {"combo.button1", "combo.button2", "combo.button3", "combo.button4", "combo.onHit"})
        CHECK(en.find("\n" + std::string(key) + " = ") != std::string::npos && ko.find("\n" + std::string(key) + " = ") != std::string::npos);
    CHECK(ui.find("key combo.onHit") != std::string::npos && ui.find("list moves") != std::string::npos && ui.find("list next") != std::string::npos);
}

// The Moves window's changes to the text: only the lines they are about, comments and order stay
static void moveText() {
    const std::string written = "# My moves\n@format combo 1\n\n# The first\nmove slash\n  title Slash # not a comment\n  button 1\n  # slow\n  windup 0.2\n\n# A cancel\nmove kick\n"
                                "  button 2\n  after[0].move slash\n  after[0].from 0.2\n  after[1].move slash2\n  after[1].onHit true\n  active 0.1\n";
    std::string t = written;
    CHECK(edit::set(t, "slash", "windup", "0.35") && t.find("  # slow\n  windup 0.35\n\n# A cancel") != std::string::npos);
    CHECK(edit::set(t, "slash", "windup", "0.2") && t == written && !edit::set(t, "none", "windup", "1"));
    CHECK(edit::set(t, "slash", "recovery", "0.5") && t.find("  windup 0.2\n  recovery 0.5\n\n# A cancel") != std::string::npos);
    CHECK(edit::set(t, "slash", "recovery", "") && t == written);
    CHECK(edit::set(t, "kick", "after[0].until", "0.5") && t.find("after[0].from 0.2\n  after[0].until 0.5\n  after[1].move") != std::string::npos);
    CHECK(edit::set(t, "kick", "windup", "0.1") && t.find("onHit true\n  windup 0.1\n  active 0.1\n") != std::string::npos);
    CHECK(edit::get(written, "kick", "after[0].from") == "0.2" && edit::get(written, "slash", "title") == "Slash # not a comment" && edit::get(written, "slash", "active").empty());
    t = written;
    edit::removeAfter(t, "kick", 0);
    CHECK(t.find("button 2\n  after[0].move slash2\n  after[0].onHit true\n  active") != std::string::npos);
    t.clear();
    edit::add(t, "a", {{"button", "1"}, {"after[0].move", ""}, {"windup", "0.2"}, {"recovery", "0.2"}});
    edit::add(t, "b", {{"button", "1"}, {"after[0].move", "a"}, {"windup", "0.2"}});
    CHECK(t == "@format combo 1\n\nmove a\n  button 1\n  windup 0.2\n  recovery 0.2\n\nmove b\n  button 1\n  after[0].move a\n  windup 0.2\n");
    Files files;
    std::vector<std::string> errors;
    CHECK(load(files, {{"combo/a.combo", t}}, errors) && errors.empty() && files.book.move[1].afterCount == 1);
    std::string noEnd = "@format combo 1\nmove a\n  button 1";
    CHECK(edit::set(noEnd, "a", "windup", "1") && noEnd == "@format combo 1\nmove a\n  button 1\n  windup 1\n");
    std::string windows = "@format combo 1\r\nmove a\r\n  button 1\r\n";
    CHECK(edit::set(windows, "a", "windup", "1") && windows == "@format combo 1\r\nmove a\r\n  button 1\r\n  windup 1\r\n");

    std::vector<edit::File> two{{"combo/a.combo", "", written}, {"combo/b.combo", "", "@format combo 1\nmove spin\n  after[0].move slash\n"}};
    edit::rename(two, "slash", "cut");
    CHECK(two[0].text.find("move cut\n  title Slash") != std::string::npos && two[0].text.find("after[0].move cut\n") != std::string::npos &&
          two[0].text.find("slash2") != std::string::npos && two[1].text.find("after[0].move cut\n") != std::string::npos);
    edit::remove(two, "cut");
    CHECK(two[0].text == "# My moves\n@format combo 1\n\n# A cancel\nmove kick\n  button 2\n  after[0].move slash2\n  after[0].onHit true\n  active 0.1\n");
    CHECK(two[1].text == "@format combo 1\nmove spin\n");
    CHECK(edit::number(0.25f) == "0.25" && edit::number(1.0f) == "1" && edit::number(0.1f + 0.2f) == "0.3" && edit::number(0.0f) == "0");
}

int main() {
    compiling();
    reading();
    phases();
    windows();
    hits();
    interruptions();
    attackSpeed();
    determinism();
    composed();
    view();
    moveText();
    example(COMBO_MODULE_DIR);
    if (g_failed) {
        std::printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    std::printf("combo tests passed\n");
    return 0;
}
