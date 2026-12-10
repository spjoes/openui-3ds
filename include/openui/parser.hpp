#pragma once

#include "openui/ast.hpp"
#include "openui/lexer.hpp"
#include "openui/schema.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace openui {

// Parse a complete (or auto-closed) OpenUI Lang program in batch mode.
Program parseProgram(const std::string& rawSource, const LibrarySpec& lib, bool isStreaming = false);

// Progressive streaming parser implementing spec/language.md section 4:
// - Caches completed statements so each chunk only parses newly completed + pending tail.
// - Auto-closes unclosed strings/brackets on the pending tail.
// - Pending statements that required implicit closing never overwrite completed statements.
// - Reconciles automatically if a fence opener changes the prepared prefix.
// - Calling finish() produces a Program byte-for-byte equivalent to parseProgram(fullText).
class StreamingParser {
public:
    explicit StreamingParser(const LibrarySpec& lib);

    void reset();
    Program push(const std::string& chunk);
    Program finish();

    const std::string& rawBuffer() const { return rawBuffer_; }
    bool isFinished() const { return finished_; }

private:
    const LibrarySpec& lib_;
    std::string rawBuffer_;
    std::string completedPrefix_;
    std::vector<std::string> completedOrder_;
    std::unordered_map<std::string, Statement> completedStmts_;
    bool finished_ = false;

    Program buildProgram(const std::vector<std::string>& order,
                         const std::unordered_map<std::string, Statement>& stmts,
                         bool incomplete,
                         bool isStreaming,
                         bool hadNonEmptyText) const;
};

// Incremental editing merge (spec/language.md section 7):
// Merges `patchSource` into `currentSource` by statement name, handles `name = null`
// deletion, and prunes statements unreachable from `root` (keeping state declarations
// and statements referenced by Query/Mutation args).
std::string mergeStatements(const std::string& currentSource, const std::string& patchSource);

// Serialize a rendered component tree + optional state defaults back to OpenUI Lang (section 9.2).
std::string serializeTree(const Value& rootComponent, const LibrarySpec& lib,
                          const std::vector<std::pair<std::string, Value>>& stateDefaults = {});

} // namespace openui
