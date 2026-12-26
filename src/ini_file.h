// Changes one line of the .ini and leaves the rest as it is: comments, order, alignment.
#pragma once
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace ini {

inline std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}
inline std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

struct Change {
    std::string key, value;  // no value: remove the line
    std::string section;     // where the line goes if the file does not have it yet
    std::string comment;     // for a new line only
};

inline std::string keyOf(const std::string& line) {  // empty: a comment, a section or nothing
    const size_t e = line.find('=');
    if (e == std::string::npos || line.find_first_of(";#") < e) return {};
    return lower(trim(line.substr(0, e)));
}

// Replaces the value. The comment after it stays in its column when there is room.
inline void setValue(std::string& line, const std::string& value) {
    const size_t e = line.find('=') + 1, stop = std::min(line.find_first_of(";#\r", e), line.size());
    size_t a = line.find_first_not_of(" \t", e);
    if (a == std::string::npos || a >= stop) {  // no value yet
        line.replace(e, stop - e, " " + value + (stop < line.size() && line[stop] != '\r' ? "  " : ""));
        return;
    }
    const size_t b = line.find_last_not_of(" \t", stop - 1) + 1;
    size_t gap = b;
    while (gap < stop && line[gap] == ' ') gap++;
    const size_t old = b - a, spaces = gap - b;
    size_t keep = spaces;
    if (stop < line.size() && line[stop] != '\r' && spaces) keep = old + spaces > value.size() ? old + spaces - value.size() : 1;
    line.replace(a, gap - a, value + std::string(keep, ' '));
}

inline std::string apply(const std::string& text, const Change& c) {
    const char* const end = text.empty() || text.find("\r\n") != std::string::npos ? "\r" : "";
    std::vector<std::string> lines;
    for (size_t a = 0; a < text.size();) {
        const size_t b = std::min(text.find('\n', a), text.size());
        lines.push_back(text.substr(a, b - a));
        a = b + 1;
    }
    const std::string key = lower(c.key);
    if (c.value.empty())
        std::erase_if(lines, [&](const std::string& l) { return keyOf(l) == key; });
    else {
        size_t last = lines.size(), section = lines.size();
        for (size_t i = 0; i < lines.size(); i++) {
            if (keyOf(lines[i]) == key) last = i;  // written twice: the last one counts
            if (trim(lines[i]) == "[" + c.section + "]") section = i;
        }
        if (last < lines.size())
            setValue(lines[last], c.value);
        else {
            if (section == lines.size()) {
                if (section && !trim(lines.back()).empty()) lines.push_back(end);
                section = lines.size();
                lines.push_back("[" + c.section + "]" + end);
            }
            size_t at = section + 1;  // after the last line of the section
            for (size_t i = at; i < lines.size() && !trim(lines[i]).starts_with("["); i++)
                if (!trim(lines[i]).empty()) at = i + 1;
            if (at == lines.size() && !lines.back().ends_with(end)) lines.back() += end;  // the file did not end with a new line
            std::string line = c.key;
            if (line.size() < 18) line.resize(18, ' ');
            line += " = " + c.value;
            if (!c.comment.empty()) line += "  ; " + c.comment;
            lines.insert(lines.begin() + at, line + end);
        }
    }
    std::string out;
    for (auto& l : lines) out += l + "\n";
    return out;
}

}  // namespace ini
