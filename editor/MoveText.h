#pragma once

#include "combo/sim/ComboFiles.h"

#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Small changes to the text of a .combo file, for the Moves window: one line at a time, so comments, blank lines and the order somebody
// wrote stay as they are. No Dear ImGui here (tests/Tests.cpp).
namespace combo::edit {

struct File {
    std::string asset, path, text; // asset: "combo/sword.combo"
    bool operator==(const File&) const = default;
};

namespace detail {

inline std::vector<std::string> split(const std::string& text) { // each line with what ends it
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size();) {
        const size_t end = text.find('\n', at);
        out.push_back(text.substr(at, end == std::string::npos ? std::string::npos : end + 1 - at));
        at += out.back().size();
    }
    return out;
}
inline std::string join(const std::vector<std::string>& lines) {
    std::string out;
    for (const std::string& l : lines) out += l;
    return out;
}
inline std::string_view body(std::string_view line) { // without the end of the line and a comment
    if (const size_t hash = line.find('#'); hash != std::string_view::npos && mealkit::text::trim(line.substr(0, hash)).empty()) return {};
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
    return line;
}
inline bool indented(std::string_view line) { return !line.empty() && (line[0] == ' ' || line[0] == '\t'); }
inline std::string ending(const std::vector<std::string>& lines) { return !lines.empty() && lines[0].size() > 1 && lines[0][lines[0].size() - 2] == '\r' ? "\r\n" : "\n"; }
inline std::string_view keyOf(std::string_view line, std::string_view& value) { return mealkit::text::firstWord(mealkit::text::trim(body(line)), value); }

// Lines of a move: the one with its name, and one past its last field. false: no such move
inline bool find(const std::vector<std::string>& lines, std::string_view move, size_t& head, size_t& end) {
    for (head = 0; head < lines.size(); ++head) {
        std::string_view rest;
        if (indented(lines[head]) || keyOf(lines[head], rest) != "move" || rest != move) continue;
        end = head + 1;
        for (size_t i = end; i < lines.size(); ++i) {
            const std::string_view b = body(lines[i]);
            if (b.empty()) continue; // a blank line or a comment: belongs to what follows
            if (!indented(b)) break;
            end = i + 1;
        }
        return true;
    }
    return false;
}

// Where a field stands when a move is written from new
inline int rank(std::string_view key) {
    if (key.starts_with("after[")) {
        const int slot = key.size() > 6 ? key[6] - '0' : 0;
        const std::string_view field = key.substr(key.find('.') + 1);
        return 10 + slot * 10 + (field == "move" ? 0 : field == "from" ? 1 : field == "until" ? 2 : 3);
    }
    const std::string_view order[] = {"title", "button"};
    for (int i = 0; i < 2; ++i)
        if (key == order[i]) return i;
    const std::string_view late[] = {"windup", "active", "recovery", "damage", "moveSpeed", "animation"};
    for (int i = 0; i < 6; ++i)
        if (key == late[i]) return 50 + i;
    return 99;
}

} // namespace detail

// What the file says for a field, "" without such a line
inline std::string get(const std::string& text, std::string_view move, std::string_view key) {
    const std::vector<std::string> lines = detail::split(text);
    size_t head = 0, end = 0;
    if (!detail::find(lines, move, head, end)) return {};
    for (size_t i = head + 1; i < end; ++i) {
        std::string_view rest;
        if (detail::keyOf(lines[i], rest) == key) return std::string(rest);
    }
    return {};
}

// Writes one field; an empty value takes the line away (the field has its default again). false: no such move
inline bool set(std::string& text, std::string_view move, std::string_view key, std::string_view value) {
    std::vector<std::string> lines = detail::split(text);
    size_t head = 0, end = 0;
    if (!detail::find(lines, move, head, end)) return false;
    const std::string nl = detail::ending(lines);
    for (size_t i = head + 1; i < end; ++i) {
        std::string_view rest;
        if (detail::keyOf(lines[i], rest) != key) continue;
        if (value.empty()) lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(i));
        else if (rest != value) lines[i] = lines[i].substr(0, lines[i].find_first_not_of(" \t")) + std::string(key) + " " + std::string(value) + nl;
        text = detail::join(lines);
        return true;
    }
    if (value.empty()) return true;
    size_t at = head + 1;
    for (size_t i = head + 1; i < end; ++i) {
        std::string_view rest;
        const std::string_view k = detail::keyOf(lines[i], rest);
        if (!k.empty() && detail::rank(k) < detail::rank(key)) at = i + 1;
    }
    if (std::string& before = lines[at - 1]; before.empty() || before.back() != '\n') before += nl;
    lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), "  " + std::string(key) + " " + std::string(value) + nl);
    text = detail::join(lines);
    return true;
}

// A move at the end of the file, with fields as set() takes them
inline void add(std::string& text, std::string_view move, const std::vector<std::pair<std::string, std::string>>& fields) {
    if (mealkit::text::trim(text).empty()) text = "@format combo " + std::to_string(kFormat.version) + "\n";
    const std::string nl = detail::ending(detail::split(text));
    if (text.back() != '\n') text += nl;
    text += nl + "move " + std::string(move) + nl;
    for (const auto& [key, value] : fields)
        if (!value.empty()) text += "  " + key + " " + value + nl;
}

// Takes one of a move's after[] entries away; the later ones move up
inline void removeAfter(std::string& text, std::string_view move, u32 slot) {
    std::vector<std::string> lines = detail::split(text);
    size_t head = 0, end = 0;
    if (!detail::find(lines, move, head, end)) return;
    for (size_t i = end; i-- > head + 1;) {
        std::string_view rest;
        const std::string_view k = detail::keyOf(lines[i], rest);
        if (!k.starts_with("after[") || k.size() < 8) continue;
        const u32 at = static_cast<u32>(k[6] - '0');
        if (at == slot) lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(i));
        else if (at > slot) lines[i][lines[i].find("after[") + 6] = static_cast<char>('0' + at - 1);
    }
    text = detail::join(lines);
}

// The move with the comment right above it. What followed it follows it no longer (in every file)
inline void remove(std::vector<File>& files, const std::string& move) {
    for (File& f : files) {
        std::vector<std::string> lines = detail::split(f.text);
        size_t head = 0, end = 0;
        if (detail::find(lines, move, head, end)) {
            bool comment = false;
            while (head > 0 && detail::body(lines[head - 1]).empty() && lines[head - 1].find('#') != std::string::npos) --head, comment = true;
            if (comment && head == 0) ++head; // the file's first line says what the file is
            while (end < lines.size() && mealkit::text::trim(detail::body(lines[end])).empty() && lines[end].find('#') == std::string::npos) ++end;
            lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(head), lines.begin() + static_cast<std::ptrdiff_t>(end));
            f.text = detail::join(lines);
        }
        std::vector<mealkit::text::Block> blocks;
        std::vector<std::string> errors;
        mealkit::text::readBlocks(f.text, kFormat, f.asset, "move", blocks, errors);
        for (const mealkit::text::Block& b : blocks)
            for (u32 a = kMaxAfter; a-- > 0;)
                for (const auto& [key, value] : b.fields)
                    if (key == "after[" + std::to_string(a) + "].move" && value == move) removeAfter(f.text, b.name, a);
    }
}

// Renames a move, and where others follow it
inline void rename(std::vector<File>& files, const std::string& move, const std::string& name) {
    for (File& f : files) {
        std::vector<std::string> lines = detail::split(f.text);
        const std::string nl = detail::ending(lines);
        for (std::string& line : lines) {
            std::string_view rest;
            const std::string_view k = detail::keyOf(line, rest);
            if (rest != move) continue;
            if (!detail::indented(line) && k == "move") line = "move " + name + nl;
            else if (detail::indented(line) && k.starts_with("after[") && k.ends_with("].move")) line = line.substr(0, line.find_first_not_of(" \t")) + std::string(k) + " " + name + nl;
        }
        f.text = detail::join(lines);
    }
}

// Seconds as a person writes them: 0.25, 1, 0.07
inline std::string number(f32 v) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.3f", static_cast<double>(v));
    std::string out = text;
    while (out.back() == '0') out.pop_back();
    if (out.back() == '.') out.pop_back();
    return out == "-0" ? "0" : out;
}

} // namespace combo::edit
