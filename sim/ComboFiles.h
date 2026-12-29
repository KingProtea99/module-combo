#pragma once

#include "combo/sim/Combo.h"

#include "mealkit/core/Hash.h"
#include "mealkit/core/SystemRegistry.h"
#include "mealkit/core/TextFormat.h"

// Reads moves from the project's assets/combo/*.combo files (docs/index.md "Writing moves"). The registered system does it by
// itself; a game that calls the functions of Combo.h loads them once at match start.
namespace combo {

inline constexpr mealkit::text::Format kFormat{"combo", 1};

// What the files hold. Not state: the same on every peer, because the files are in the content hash
struct Files {
    mealkit::sim::Table<MoveRow> table; // files in name order, moves in file order
    Book book;
    u32 numbering = 0; // changes when moves are numbered differently

    // The move's name, valid as long as this object
    const char* name(u32 move) const { return table.id(move).c_str(); }
};

// false (errors say why, with file and line) leaves no moves
inline bool load(Files& out, const std::vector<mealkit::systems::SourceFile>& files, std::vector<std::string>& errors) {
    out = {};
    const size_t before = errors.size();
    std::vector<std::string> where;
    for (const mealkit::systems::SourceFile& f : files) {
        std::vector<mealkit::text::Block> blocks;
        mealkit::text::readBlocks(f.text, kFormat, f.asset, "move", blocks, errors);
        for (const mealkit::text::Block& b : blocks) {
            const std::string at = f.asset + "(" + std::to_string(b.line) + "): ";
            if (!b.args.empty()) errors.push_back(at + b.name + ": a move's name is one word");
            if (out.table.find(b.name) != mealkit::kNoRow) {
                errors.push_back(at + b.name + ": another file has a move with this name");
                continue;
            }
            MoveRow row;
            std::string warnings;
            mealkit::reflect::fromText(mealkit::reflect::typeOf<MoveRow>(), &row, b.fields, &warnings);
            if (!warnings.empty()) errors.push_back(at + b.name + ": " + warnings);
            out.table.ids.push_back(b.name);
            out.table.rows.push_back(std::move(row));
            where.push_back(at);
        }
    }
    compile(out.table, out.book, errors, where);
    if (errors.size() != before) out.book = {};
    mealkit::Hasher h;
    for (const std::string& id : out.table.ids) h.bytes(id.data(), id.size() + 1);
    out.numbering = static_cast<u32>(h.value ^ (h.value >> 32));
    return errors.size() == before;
}

} // namespace combo
