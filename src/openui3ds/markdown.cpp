#include "openui3ds/markdown.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace openui3ds {
namespace md {

namespace {

bool isAlnum(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t");
    return s.substr(a, b - a + 1);
}

size_t leadingSpaces(const std::string& s) {
    size_t n = 0;
    for (char c : s) {
        if (c == ' ') n += 1;
        else if (c == '\t') n += 4;
        else break;
    }
    return n;
}

// Finds the closing delimiter for an emphasis run starting at `from`, skipping code spans.
size_t findClosing(const std::string& s, size_t from, const std::string& delim) {
    size_t i = from;
    while (i < s.size()) {
        if (s[i] == '`') {
            size_t j = s.find('`', i + 1);
            if (j == std::string::npos) return std::string::npos;
            i = j + 1;
            continue;
        }
        if (s[i] == '\\') { i += 2; continue; }
        if (s.compare(i, delim.size(), delim) == 0) {
            // single * or _ must not be the first half of a ** or __
            if (delim.size() == 1 && i + 1 < s.size() && s[i + 1] == delim[0]) { i += 2; continue; }
            if (delim == "_" && i + 1 < s.size() && isAlnum(s[i + 1])) { ++i; continue; }
            if (i > 0 && s[i - 1] == ' ') { ++i; continue; } // closing run can't follow a space
            // In "***", a closing "**" is the last two, leaving the first to close an inner "*"
            while (delim.size() == 2 && i + 2 < s.size() && s[i + 2] == delim[0]) ++i;
            return i;
        }
        ++i;
    }
    return std::string::npos;
}

void parseInto(const std::string& s, uint8_t style, const std::string& url, std::vector<Span>& out) {
    std::string buf;
    auto flush = [&]() {
        if (buf.empty()) return;
        if (!out.empty() && out.back().style == style && out.back().url == url) {
            out.back().text += buf;
        } else {
            out.push_back({buf, style, url});
        }
        buf.clear();
    };

    size_t i = 0;
    while (i < s.size()) {
        char c = s[i];
        if (c == '\\' && i + 1 < s.size() && std::ispunct(static_cast<unsigned char>(s[i + 1]))) {
            buf += s[i + 1];
            i += 2;
            continue;
        }
        if (c == '`') {
            size_t j = s.find('`', i + 1);
            if (j != std::string::npos && j > i + 1) {
                flush();
                out.push_back({s.substr(i + 1, j - i - 1), static_cast<uint8_t>(style | Code), url});
                i = j + 1;
                continue;
            }
        }
        if (c == '[' && !(style & Link)) {
            size_t close = s.find("](", i + 1);
            size_t end = (close == std::string::npos) ? std::string::npos : s.find(')', close + 2);
            if (end != std::string::npos && s.find('\n', i) > end) {
                std::string label = s.substr(i + 1, close - i - 1);
                std::string target = trim(s.substr(close + 2, end - close - 2));
                flush();
                parseInto(label.empty() ? target : label, static_cast<uint8_t>(style | Link), target, out);
                i = end + 1;
                continue;
            }
        }
        if ((s.compare(i, 2, "**") == 0 || s.compare(i, 2, "__") == 0 || s.compare(i, 2, "~~") == 0) &&
            i + 2 < s.size() && s[i + 2] != ' ') {
            std::string delim = s.substr(i, 2);
            if (delim != "__" || i == 0 || !isAlnum(s[i - 1])) {
                size_t j = findClosing(s, i + 2, delim);
                if (j != std::string::npos && j > i + 2) {
                    flush();
                    uint8_t add = (delim == "~~") ? Strike : Bold;
                    parseInto(s.substr(i + 2, j - i - 2), static_cast<uint8_t>(style | add), url, out);
                    i = j + 2;
                    continue;
                }
            }
        }
        if ((c == '*' || c == '_') && i + 1 < s.size() && s[i + 1] != ' ' && s[i + 1] != c &&
            (c == '*' || i == 0 || !isAlnum(s[i - 1]))) {
            size_t j = findClosing(s, i + 1, std::string(1, c));
            if (j != std::string::npos && j > i + 1) {
                flush();
                parseInto(s.substr(i + 1, j - i - 1), static_cast<uint8_t>(style | Italic), url, out);
                i = j + 1;
                continue;
            }
        }
        buf += c;
        ++i;
    }
    flush();
}

bool isRule(const std::string& t) {
    if (t.size() < 3) return false;
    char m = t[0];
    if (m != '-' && m != '*' && m != '_') return false;
    int count = 0;
    for (char c : t) {
        if (c == m) ++count;
        else if (c != ' ') return false;
    }
    return count >= 3;
}

bool isTableSeparator(const std::string& t) {
    if (t.find('-') == std::string::npos) return false;
    for (char c : t) {
        if (c != '|' && c != '-' && c != ':' && c != ' ') return false;
    }
    return true;
}

std::vector<std::string> splitTableRow(const std::string& t) {
    std::string row = t;
    if (!row.empty() && row.front() == '|') row.erase(0, 1);
    if (!row.empty() && row.back() == '|') row.pop_back();
    std::vector<std::string> cells;
    std::string cur;
    for (size_t i = 0; i < row.size(); ++i) {
        if (row[i] == '\\' && i + 1 < row.size() && row[i + 1] == '|') { cur += '|'; ++i; continue; }
        if (row[i] == '|') { cells.push_back(trim(cur)); cur.clear(); continue; }
        cur += row[i];
    }
    cells.push_back(trim(cur));
    return cells;
}

// "- item", "* item", "+ item" -> marker length, else 0
size_t bulletMarker(const std::string& t) {
    if (t.size() >= 2 && (t[0] == '-' || t[0] == '*' || t[0] == '+') && t[1] == ' ') return 2;
    return 0;
}

// "12. item" or "3) item" -> marker length and number, else 0
size_t numberMarker(const std::string& t, int& number) {
    size_t i = 0;
    while (i < t.size() && i < 9 && std::isdigit(static_cast<unsigned char>(t[i]))) ++i;
    if (i == 0 || i + 1 >= t.size() || (t[i] != '.' && t[i] != ')') || t[i + 1] != ' ') return 0;
    number = std::atoi(t.substr(0, i).c_str());
    return i + 2;
}

} // namespace

std::vector<Span> parseInline(const std::string& text) {
    std::vector<Span> out;
    parseInto(text, Plain, "", out);
    return out;
}

std::string plainText(const std::vector<Span>& spans) {
    std::string out;
    for (const auto& s : spans) out += s.text;
    return out;
}

std::vector<Block> parse(const std::string& text) {
    std::vector<std::string> lines;
    {
        std::istringstream ss(text);
        std::string l;
        while (std::getline(ss, l)) {
            if (!l.empty() && l.back() == '\r') l.pop_back();
            lines.push_back(l);
        }
    }

    std::vector<Block> blocks;
    Block cur;
    std::string curText;
    bool open = false;

    auto flush = [&]() {
        if (!open) return;
        cur.spans = parseInline(curText);
        blocks.push_back(std::move(cur));
        cur = Block{};
        curText.clear();
        open = false;
    };
    auto begin = [&](BlockType type, int level, const std::string& body) {
        flush();
        cur.type = type;
        cur.level = level;
        curText = body;
        open = true;
    };

    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        std::string t = trim(line);
        size_t indent = leadingSpaces(line);

        if (t.empty()) {
            flush();
            continue;
        }

        // Fenced code
        if (t.rfind("```", 0) == 0 || t.rfind("~~~", 0) == 0) {
            flush();
            std::string fence = t.substr(0, 3);
            Block b;
            b.type = BlockType::CodeBlock;
            b.language = trim(t.substr(3));
            std::string code;
            size_t j = i + 1;
            for (; j < lines.size(); ++j) {
                if (trim(lines[j]).rfind(fence, 0) == 0) break;
                if (!code.empty()) code += '\n';
                code += lines[j];
            }
            b.code = code;
            blocks.push_back(std::move(b));
            i = j; // skip closing fence (or run to the end while streaming)
            continue;
        }

        // Heading
        if (t[0] == '#') {
            size_t n = 0;
            while (n < t.size() && t[n] == '#') ++n;
            if (n <= 6 && (n == t.size() || t[n] == ' ')) {
                std::string body = trim(t.substr(n));
                while (!body.empty() && body.back() == '#') body.pop_back();
                begin(BlockType::Heading, static_cast<int>(n), trim(body));
                flush();
                continue;
            }
        }

        if (isRule(t)) {
            flush();
            Block b;
            b.type = BlockType::Rule;
            blocks.push_back(std::move(b));
            continue;
        }

        // Pipe table: a header row followed by a |---| separator
        if (t[0] == '|' && i + 1 < lines.size() && isTableSeparator(trim(lines[i + 1]))) {
            flush();
            Block b;
            b.type = BlockType::Table;
            auto addRow = [&](const std::string& rowText) {
                std::vector<std::vector<Span>> cells;
                for (const auto& cell : splitTableRow(rowText)) cells.push_back(parseInline(cell));
                b.rows.push_back(std::move(cells));
            };
            addRow(t);
            size_t j = i + 2;
            for (; j < lines.size(); ++j) {
                std::string r = trim(lines[j]);
                if (r.empty() || r[0] != '|') break;
                addRow(r);
            }
            blocks.push_back(std::move(b));
            i = j - 1;
            continue;
        }

        // Block quote (consecutive lines merge)
        if (t[0] == '>') {
            std::string body = trim(t.substr(1));
            if (open && cur.type == BlockType::Quote) {
                curText += body.empty() ? "\n" : ("\n" + body);
            } else {
                begin(BlockType::Quote, 0, body);
            }
            continue;
        }

        int level = std::min(3, static_cast<int>(indent / 2));
        if (size_t m = bulletMarker(t)) {
            std::string body = t.substr(m);
            if (body.rfind("[X] ", 0) == 0) body[1] = 'x'; // task list items keep their [ ] / [x] text
            begin(BlockType::Bullet, level, body);
            continue;
        }
        int number = 0;
        if (size_t m = numberMarker(t, number)) {
            begin(BlockType::Numbered, level, t.substr(m));
            cur.number = number;
            continue;
        }

        // Plain text: continues the open paragraph, list item or quote; a single newline is a
        // line break (models use them that way far more often than as soft wraps).
        if (open && cur.type != BlockType::Heading) {
            bool listContinuation = (cur.type == BlockType::Bullet || cur.type == BlockType::Numbered) && indent > 0;
            curText += listContinuation ? (" " + t) : ("\n" + t);
        } else {
            begin(BlockType::Paragraph, 0, t);
        }
    }
    flush();
    return blocks;
}

} // namespace md
} // namespace openui3ds
