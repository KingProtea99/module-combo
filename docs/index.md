# Combos

Attack chains for melee fights: a press starts a slash, a second one at the right moment goes on with a back slash, a third with the big blow. Each move has a time before it hits, a time in which it hits and a time after it. Presses that come a little early are remembered, and some moves can cut the one before them short, if you like only when it hit somebody.
- Version 0.2.0, engine 0.9.74 or newer, no other source modules needed (goes well with `health` and `effects`)
- Moves: `assets/combo/*.combo`, example `docs/examples/sword.combo`
- State: `combo::Fighter` (whole numbers only: it is hashed, saved in snapshots and rewound like other state)
- Simulation: `sim/Combo.h` (rules), `sim/ComboFiles.h` (reading the files), `sim/ComboSystem.h` (module composition), screen: `view/ComboView.h`
- UI: `modules/combo/ui/combo_chain.ui` (view model `combo::ChainVm`)

![The chain display](images/chain.png)

## In the editor

[Modules] > combo > **Demo**, once the project's game code is built. Press two buttons against a dummy and watch the timeline: the parts of each move, when the next press goes on, and how long an early press is kept. The window ends with the code a game needs for it.

![The combo demo](images/demo.png)

[Modules] > combo > **Moves** (also Window > Module Windows) shows the moves of your project on a timeline. Without any it makes the first file for you.

![The Moves window](images/moves.png)

- Each move is a bar: yellow before it hits, red while it hits, blue after that. Drag an edge to change the time.
- The green bars below it are the moves that can follow. Drag their ends to change from when and until when the press counts, or the whole bar to move it. An outline waits for a hit. They catch at the edges of the move's parts.
- The **+** beside a name adds a move that follows, a new one or one you have. **Add move** makes one that opens a chain.
- The fields of the chosen move are on the right: its name, title, animation, button, damage, movement speed and which moves it follows.
- **Try it**: press the buttons (or the keys 1 to 4) and watch the line run through the chain, by the same rules as the game. Switch **It hits** off to see what a miss changes.
- Ctrl+wheel zooms, Shift+wheel moves along, Ctrl+Z and Ctrl+Y undo and redo. The file is written when you let go of the mouse, line by line, so your comments and order stay. A file somebody else changes is read again.
- What is wrong with a chain is written below, with file and line. In solo play, a game that uses the `combo` system takes the change at once.

The bars stand on the game's ticks: at 30 ticks a second 0.15 s becomes 5 ticks (0.17 s). The window doesn't show the animation itself; play the game for that.

## Writing moves

The same as text. Copy `modules/combo/docs/examples/sword.combo` to your project's `assets/combo/` and change it. All files in that folder together have at most 32 moves.

```
@format combo 1

move slash
  title Slash
  button 1
  windup 0.2
  active 0.1
  recovery 0.4
  damage 10
  moveSpeed 0.5
  animation sword_slash

move kick
  title Kick
  button 2
  after[0].move slash
  after[0].from 0.2
  after[0].onHit true
  windup 0.1
  active 0.1
  recovery 0.3
  damage 8
```

| Field | Meaning |
|---|---|
| `title` | Its name on the screen, or a key of your strings files. Left out: the move's own name |
| `button` | 1 to 4. What they are on a keyboard or gamepad is your game's choice |
| `windup`, `active`, `recovery` | Seconds before it hits, in which it hits, and after that. `active 0` is a move that hits nobody |
| `damage` | Points, given to each one it hits |
| `moveSpeed` | Movement speed while the move lasts. 1: normal, 0: stands still |
| `animation` | Name of the clip to show |
| `after[0]` to `after[2]` | The moves it can follow. A move without them opens a chain |
| `after[n].move` | The earlier move |
| `after[n].from`, `after[n].until` | The seconds in the earlier move, counted from its start, between which this one may start. Left out or 0: from the end of its hits, until its end. To allow it from the start, write `from 0.04`. The same time in both, its whole length: right when it is over |
| `after[n].onHit` | Only when the earlier move hit somebody |

The next move starts at once and cuts off the rest of the earlier one. So a `from` before the end of the hits is a cancel, and a late `from` makes the player wait.

A mistake is named with its file and line when the match starts: an unknown move, a time that never comes, a move no chain leads to, or two moves that the same press could mean at the same moment.

## Adding

```
tools\module.ps1 add -Project <your project> combo
```

Without code, use the system under "Designer surface". This is for a game that calls the functions itself:

```cpp
// sim/World.h
#include "combo/sim/ComboFiles.h"
MEALKIT_FIELD(combo::Fighter, fighter, {}, "Attack chain");   // in Pawn
combo::Files moves;                                           // in World, beside the tables (not state)

// At match start
std::vector<mealkit::systems::SourceFile> files;
for (const mealkit::AssetFile& f : mealkit::listAssetFiles("combo", ".combo")) {
    files.push_back({f.asset, {}});
    mealkit::readTextFile(f.path, files.back().text);
}
std::vector<std::string> errors;
if (!combo::load(moves, files, errors)) ...                   // log the errors: they name the file, the line and what is wrong

// Every tick, for each pawn, in this order
if (command.attack) combo::press(pawn.fighter, 1, tick);      // the button went down on this tick
for (const combo::Change& c : combo::step(pawn.fighter, moves.book, buffer, tick)) onCombo(pawn, c);
if (combo::hitActive(pawn.fighter, moves.book, tick))
    for (const u32 slot : inFrontOf(pawn))                    // your own query, without the pawn itself
        if (combo::tryHit(pawn.fighter, moves.book, slot, tick)) hurt(slot, moves.book.move[pawn.fighter.move].damage);
```

- **A held button is not many presses.** Call `press` only on the tick the button goes down (`ctx.actions.pressed("attack")` in the view, sent as a command), not on every tick it is held.
- `buffer` is how many ticks a press is remembered, such as `mealkit::Ticks::seconds(0.2f).value`.
- `tryHit` is true once for each object and move, so a blow that lasts several ticks hurts once. It knows the slots 0 to 63.
- Multiply the pawn's speed by `combo::moveSpeed(pawn.fighter, moves.book) / 1000.0f`.
- `combo::interrupt(pawn.fighter, moves.book, ticks, tick)` ends the chain when the pawn is hurt, stunned or dead. `combo::setAttackSpeed(pawn.fighter, 1.5f)` counts for the moves that start after it.

## Animation and display

```cpp
#include "combo/view/ComboView.h"
const combo::Animation a = combo::animation(pawn.fighter, moves.book, moves.table, tick, part);  // part: 0 to 1 on the way to the next tick
if (!a.clip.empty()) ...                                      // asset::samplePose of the clip named a.clip, at a.seconds
combo::fill(vm, pawn.fighter, moves.book, moves.table, tick, ctx.strings);                       // combo::ChainVm, every frame
```

Make the clip as long as the move, with the blow where `windup` ends. With another attack speed each part is stretched like its ticks, so the blow in the picture still falls on the tick that hits.

Put `use chain modules/combo/ui/combo_chain.ui` in your HUD, or copy the file to change its look. It shows the last 8 moves of the chain and the buttons that go on: green when a press starts the move now, with a yellow frame when the press is remembered. The buttons are called 1 to 4 until your strings files say `combo.button1 = Light`.

## Designer surface

System `combo`, for module composition (engine docs/MODULES.md "Composition"). Its moves are the files `assets/combo/*.combo`.

```
kind Pawn
  use combo
    buffer 0.2
    stagger 0.3
    speed @effects.speed
  use health
  use effects

order
  effects
  combo
  health
  flow
```

```
row hit_hurts
when combo.hit
run health.damage
target Other

row hurt_staggers
when health.damaged
run combo.interrupt

row kick_poisons
when combo.landed
from kick
run effects.apply
target Other
amount 3
```

| | |
|---|---|
| Attaches to | any object that fights |
| Numbers | `buffer`: how long a press is remembered (s). `stagger`: how long no move starts after an interruption (s) |
| Rows | `assets/combo/*.combo` |
| Scene objects | none |
| Events | `started`, `active` (its hits begin), `hit` (value: the damage), `landed` (the same moment as `hit`, value 1), `ended`, `finished` (the chain ended with a move that nothing follows), `dropped` (it ended before that: no press in time, or interrupted). `from` picks one move by name. `Other` in `hit` and `landed` is who was hit |
| Actions | `press` (`amount`: the button, 1 to 4), `interrupt` (`duration`: the stagger, 0: the one in Numbers), `hit` (`amount`: the slot of who was hit; for game code, below) |
| Inputs | `attackSpeed` (1 = normal, 0.1 to 10), `speed` (a movement speed that another system gives) |
| Outputs | `speed`: movement speed multiplier, the input `speed` times the move's `moveSpeed` |
| UI bindings | `combo::ChainVm`: `open`, `moves` (`text`, `now`), `next` (`button`, `text`, `ready`, `needsHit`, `remembered`) |
| Rule conditions and effects | none |

- A row's amount is multiplied by the event's value. Use `hit` for damage: `amount 1` is the move's damage, `amount 2` twice that. Use `landed` for everything else, such as the number of an effect.
- `effects` gives the output `speed` too, and a game reads the first one in the file. So write `use combo` above `use effects` and feed one into the other, as above: then a slowed fighter who attacks is slowed by both. With the game's code below, `combo` steps before `effects`, so a slow that begins or ends shows in `speed` one tick later.
- For `attackSpeed` without a wire, set it from game code: `if (combo::Combo* c = parts.edit<combo::Combo>("Pawn", slot, "combo")) combo::setAttackSpeed(c->fighter, 1.5f);`. It stays until you set another.
- A row can `press` too, but it runs after `combo` has stepped, so the press counts from the next tick on. With `buffer 0` it is forgotten by then.

**What the game's code does.** Only the game knows who presses and who stands in front of whom, so it steps this system itself, reports the hits, and then lets the other systems and the rows run:

```cpp
#include "combo/sim/ComboSystem.h"
runner.stepByGame({"combo"});                                 // once, before runner.setup

// every tick
runner.clearEvents();
if (command.attack) runner.act(parts, "Pawn", id, "combo", "press", 1.0f, tick);
runner.setVisitors("Pawn", slots, points, count);             // the objects that Other and All mean in the rows
runner.stepSystem(parts, tick, "combo");
const combo::Files* moves = runner.fileData<combo::Files>("combo");
const combo::Combo* c = combo::comboOf(parts, "Pawn", id.slot);
if (moves && c && combo::hitActive(c->fighter, moves->book, tick))
    for (const u32 slot : inFrontOf(id.slot))                 // your own query, without the pawn itself
        runner.act(parts, "Pawn", id, "combo", "hit", static_cast<f32>(slot), tick);
runner.step(parts, tick);                                     // everything else, and the rows: Other is hurt on this tick
```

- The action `hit` does nothing outside the ticks that hit, and nothing the second time for the same object and move. Reporting too often is safe.
- `setVisitors` is needed for `target Other`: the slot of who was hit is looked up among objects of the kind given there. So everyone who can be hit is of one kind, with a slot below 64.
- The view draws with `combo::fill(vm, c->fighter, moves->book, moves->table, tick, ctx.strings)`, and movement reads `parts.value("Pawn", slot, "speed", 1.0f)`.

Saving a file while a match runs in the editor changes the running moves. Adding, removing or renaming a move ends the chains that run.

## Rules

- A move that starts on tick `s` with a windup of `w` ticks, `a` active and `r` recovery hits on the ticks `s + w` to `s + w + a - 1` and is over on tick `s + w + a + r`. With `windup 0` it hits on the tick it starts.
- `from` and `until` are both included. A press in between starts the next move on its own tick.
- A press on tick `p` counts on the ticks `p` to `p + buffer`. Only the newest press is remembered. If the chain ends first, it opens a new one on that tick.
- A hit counts for `onHit` from the next tick on.
- One press starts one move, and a fighter starts at most one move a tick.
- While a chain runs, no other chain opens.
- Attack speed is taken when a move starts and kept until its end. Each part is divided by it and rounded to whole ticks, but a part that exists keeps at least one. The windows stay where they were in the move, and none is lost by the rounding. If two windows for the same button touch because of it, the move written first counts.
- After an interruption no move starts for the time of the stagger. A press in that time is remembered as always.

## Reference

| Function | What it does |
|---|---|
| `load` (`ComboFiles.h`), `compile` | Files, or rows, to rules, with what is wrong in them |
| `press`, `step` | A button went down; every tick |
| `hitActive`, `tryHit` | Whether to look for someone to hit; once per object and move |
| `interrupt`, `setAttackSpeed` | Ends the chain, with a stagger; speed of the moves to come |
| `moving`, `phase`, `progress`, `timing`, `moveSpeed` | The current move: whether there is one, which part, 0 to 1, its ticks, its movement speed |
| `next`, `window` | The move a button starts now; when a follow-up may start |
| `Files`, `comboOf` (`ComboSystem.h`) | The composed system's moves and its state, for rules and view code |
| `animation`, `fill` (`ComboView.h`) | Clip and time; values of the display |

## Version history

- 0.2.0: the Moves window, moves and chains on a timeline
- 0.1.1: the game text in Japanese, Chinese (Simplified and Traditional), Spanish, French, German and Brazilian Portuguese (machine translated)
- 0.1.0: first version
