#pragma once

#include "openui/ast.hpp"
#include "openui/lexer.hpp"
#include "openui/schema.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace openui {

// Parses a whole program at once, auto-closing unclosed strings and brackets. isStreaming
// skips the errors that only apply to a finished response (no statements, no root).
Program parseProgram(const std::string& rawSource, const LibrarySpec& lib, bool isStreaming = false);

// Streaming parser (spec/language.md section 4).
// - Completed statements are cached; each chunk parses only new statements and the pending tail.
// - The pending tail is auto-closed. A statement that needed auto-closing never replaces a
//   completed one.
// - If a fence opener changes the prepared prefix, it reparses.
// - Until a content marker or a code fence arrives, source preparation reuses the work done on
//   complete lines.
// - finish() returns the same Program as parseProgram(fullText). It parses only the text past
//   the cached statements when the final text still starts with them.
class StreamingParser {
public:
    explicit StreamingParser(const LibrarySpec& lib);

    void reset();
    Program push(const std::string& chunk);
    Program finish();

    // false: prepare the whole buffer on every push and batch-parse it in finish(), as before
    // the incremental paths existed. Tests use it as the reference.
    void setReuseWork(bool reuse) { reuseWork_ = reuse; }

    const std::string& rawBuffer() const { return rawBuffer_; }
    bool isFinished() const { return finished_; }

private:
    const LibrarySpec& lib_;
    std::string rawBuffer_;
    std::string completedPrefix_;
    CloseScan completedScan_;  // autoClose's state at the end of completedPrefix_
    bool completedSplitDiffers_ = false;  // a batch parse would split completedPrefix_ elsewhere
    StreamingSourcePrep prep_;
    std::string fullPrepared_;  // when not reusing work
    bool reuseWork_ = true;
    std::vector<std::string> completedOrder_;
    std::unordered_map<std::string, Statement> completedStmts_;
    bool finished_ = false;

    Program buildProgram(const std::vector<std::string>& order,
                         const std::unordered_map<std::string, Statement>& stmts,
                         bool incomplete,
                         bool isStreaming,
                         bool hadNonEmptyText) const;
};

// Edit merge (spec/language.md section 7). Merges patchSource into currentSource by statement
// name, deletes `name = null` statements, and prunes statements unreachable from `root`
// (state declarations and statements used by Query/Mutation args are kept).
std::string mergeStatements(const std::string& currentSource, const std::string& patchSource);

// Writes a rendered tree back to OpenUI Lang (spec/language.md section 9.2): the entry
// statement first, then every other named component, children before parents, then the
// given state declarations.
std::string serializeTree(const Value& root, const LibrarySpec& lib,
                          const std::vector<std::pair<std::string, Value>>& stateDefaults = {});

} // namespace openui
