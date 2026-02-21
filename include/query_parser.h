#pragma once

#include "query_lang.h"
#include <string>
#include <vector>

namespace lsm {

// ---------------------------------------------------------------------------
// Token types for the LSMQL lexer
// ---------------------------------------------------------------------------
enum class TokenType {
    // Keywords
    KW_PUT, KW_GET, KW_DELETE, KW_EXISTS,
    KW_SCAN, KW_KEYS, KW_COUNT,
    KW_ALL, KW_PREFIX, KW_RANGE, KW_FROM, KW_TO, KW_LIMIT, KW_WHERE,
    KW_BEGIN, KW_COMMIT,
    KW_SHOW, KW_STATS, KW_TABLES, KW_CONFIG,
    KW_EXPLAIN,
    KW_HELP, KW_CLEAR, KW_EXIT, KW_QUIT,

    // Literals
    STRING_LIT,
    INTEGER_LIT,

    // Special
    END_OF_INPUT,
    UNKNOWN_TOK
};

struct Token {
    TokenType   type;
    std::string text;
    size_t      pos;
};

// ---------------------------------------------------------------------------
// Lexer – converts an input string into a stream of tokens
// ---------------------------------------------------------------------------
class Lexer {
public:
    explicit Lexer(const std::string& input);
    Token next_token();
    Token peek_token();
    bool  has_more() const;

private:
    std::string input_;
    size_t      pos_;

    void  skip_whitespace();
    Token read_string();
    Token read_bare_word();
    Token read_integer();
    TokenType keyword_lookup(const std::string& word) const;
};

// ---------------------------------------------------------------------------
// Parser – produces a QueryNode AST from an input string
// ---------------------------------------------------------------------------
class QueryParser {
public:
    static QueryNode parse(const std::string& input);
    static QueryNode parse(const std::string& input, std::string& error);

private:
    explicit QueryParser(const std::string& input);

    QueryNode parse_query();
    QueryNode parse_put();
    QueryNode parse_get();
    QueryNode parse_delete();
    QueryNode parse_exists();
    QueryNode parse_scan();
    QueryNode parse_keys();
    QueryNode parse_count();
    QueryNode parse_show();
    QueryNode parse_explain();

    int  try_parse_limit();
    Token expect(TokenType type, const std::string& context);
    Token consume();
    Token peek();
    bool  match(TokenType type);
    std::string read_string_value(const std::string& context);

    Lexer       lexer_;
    std::string error_;
};

} // namespace lsm
