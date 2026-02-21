#include "query_parser.h"
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace lsm {

// ===================================================================
//  Lexer
// ===================================================================

Lexer::Lexer(const std::string& input) : input_(input), pos_(0) {}

bool Lexer::has_more() const {
    size_t p = pos_;
    while (p < input_.size() && std::isspace(static_cast<unsigned char>(input_[p])))
        ++p;
    return p < input_.size();
}

void Lexer::skip_whitespace() {
    while (pos_ < input_.size() && std::isspace(static_cast<unsigned char>(input_[pos_])))
        ++pos_;
}

Token Lexer::read_string() {
    char quote = input_[pos_];
    ++pos_;
    std::string result;
    while (pos_ < input_.size() && input_[pos_] != quote) {
        if (input_[pos_] == '\\' && pos_ + 1 < input_.size()) {
            ++pos_;
            switch (input_[pos_]) {
                case 'n':  result += '\n'; break;
                case 't':  result += '\t'; break;
                case '\\': result += '\\'; break;
                case '"':  result += '"';  break;
                case '\'': result += '\''; break;
                default:   result += input_[pos_]; break;
            }
        } else {
            result += input_[pos_];
        }
        ++pos_;
    }
    if (pos_ < input_.size()) ++pos_;
    return {TokenType::STRING_LIT, result, pos_};
}

Token Lexer::read_integer() {
    size_t start = pos_;
    while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_])))
        ++pos_;
    return {TokenType::INTEGER_LIT, input_.substr(start, pos_ - start), start};
}

TokenType Lexer::keyword_lookup(const std::string& word) const {
    std::string upper = word;
    std::transform(upper.begin(), upper.end(), upper.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });

    if (upper == "PUT")     return TokenType::KW_PUT;
    if (upper == "SET")     return TokenType::KW_PUT;
    if (upper == "INSERT")  return TokenType::KW_PUT;
    if (upper == "GET")     return TokenType::KW_GET;
    if (upper == "SELECT")  return TokenType::KW_GET;
    if (upper == "READ")    return TokenType::KW_GET;
    if (upper == "DELETE")  return TokenType::KW_DELETE;
    if (upper == "REMOVE")  return TokenType::KW_DELETE;
    if (upper == "DEL")     return TokenType::KW_DELETE;
    if (upper == "EXISTS")  return TokenType::KW_EXISTS;
    if (upper == "SCAN")    return TokenType::KW_SCAN;
    if (upper == "KEYS")    return TokenType::KW_KEYS;
    if (upper == "COUNT")   return TokenType::KW_COUNT;
    if (upper == "ALL")     return TokenType::KW_ALL;
    if (upper == "PREFIX")  return TokenType::KW_PREFIX;
    if (upper == "RANGE")   return TokenType::KW_RANGE;
    if (upper == "FROM")    return TokenType::KW_FROM;
    if (upper == "TO")      return TokenType::KW_TO;
    if (upper == "LIMIT")   return TokenType::KW_LIMIT;
    if (upper == "WHERE")   return TokenType::KW_WHERE;
    if (upper == "BEGIN")   return TokenType::KW_BEGIN;
    if (upper == "COMMIT")  return TokenType::KW_COMMIT;
    if (upper == "SHOW")    return TokenType::KW_SHOW;
    if (upper == "STATS")   return TokenType::KW_STATS;
    if (upper == "TABLES")  return TokenType::KW_TABLES;
    if (upper == "CONFIG")  return TokenType::KW_CONFIG;
    if (upper == "EXPLAIN") return TokenType::KW_EXPLAIN;
    if (upper == "HELP")    return TokenType::KW_HELP;
    if (upper == "CLEAR")   return TokenType::KW_CLEAR;
    if (upper == "CLS")     return TokenType::KW_CLEAR;
    if (upper == "EXIT")    return TokenType::KW_EXIT;
    if (upper == "QUIT")    return TokenType::KW_QUIT;

    return TokenType::STRING_LIT;
}

Token Lexer::read_bare_word() {
    size_t start = pos_;
    while (pos_ < input_.size() &&
           !std::isspace(static_cast<unsigned char>(input_[pos_])) &&
           input_[pos_] != '"' && input_[pos_] != '\'') {
        ++pos_;
    }
    std::string word = input_.substr(start, pos_ - start);
    TokenType type = keyword_lookup(word);
    return {type, word, start};
}

Token Lexer::next_token() {
    skip_whitespace();
    if (pos_ >= input_.size())
        return {TokenType::END_OF_INPUT, "", pos_};

    char c = input_[pos_];
    if (c == '"' || c == '\'')
        return read_string();
    if (std::isdigit(static_cast<unsigned char>(c)))
        return read_integer();
    return read_bare_word();
}

Token Lexer::peek_token() {
    size_t saved = pos_;
    Token t = next_token();
    pos_ = saved;
    return t;
}

// ===================================================================
//  Parser
// ===================================================================

QueryParser::QueryParser(const std::string& input) : lexer_(input) {}

QueryNode QueryParser::parse(const std::string& input) {
    std::string err;
    QueryNode node = parse(input, err);
    if (!err.empty()) {
        node.type = QueryType::UNKNOWN;
        node.key = err;
    }
    return node;
}

QueryNode QueryParser::parse(const std::string& input, std::string& error) {
    if (input.empty()) {
        error = "";
        QueryNode n;
        n.type = QueryType::UNKNOWN;
        return n;
    }
    QueryParser parser(input);
    QueryNode node = parser.parse_query();
    error = parser.error_;
    return node;
}

Token QueryParser::consume() { return lexer_.next_token(); }
Token QueryParser::peek()    { return lexer_.peek_token(); }

bool QueryParser::match(TokenType type) {
    if (peek().type == type) {
        consume();
        return true;
    }
    return false;
}

Token QueryParser::expect(TokenType type, const std::string& context) {
    Token t = consume();
    if (t.type != type) {
        error_ = "Expected " + context + " but got '" + t.text + "'";
        return {TokenType::UNKNOWN_TOK, "", 0};
    }
    return t;
}

std::string QueryParser::read_string_value(const std::string& context) {
    Token t = consume();
    if (t.type == TokenType::STRING_LIT || t.type == TokenType::INTEGER_LIT)
        return t.text;
    // Bare words that weren't recognized as keywords can be string values
    if (t.type != TokenType::END_OF_INPUT && t.type != TokenType::UNKNOWN_TOK)
        return t.text;
    error_ = "Expected " + context + " but got '" + t.text + "'";
    return "";
}

int QueryParser::try_parse_limit() {
    if (peek().type == TokenType::KW_LIMIT) {
        consume();
        Token t = consume();
        if (t.type == TokenType::INTEGER_LIT)
            return std::stoi(t.text);
        error_ = "Expected integer after LIMIT";
    }
    return -1;
}

QueryNode QueryParser::parse_query() {
    Token first = peek();

    switch (first.type) {
        case TokenType::KW_PUT:      return parse_put();
        case TokenType::KW_GET:      return parse_get();
        case TokenType::KW_DELETE:   return parse_delete();
        case TokenType::KW_EXISTS:   return parse_exists();
        case TokenType::KW_SCAN:     return parse_scan();
        case TokenType::KW_KEYS:     return parse_keys();
        case TokenType::KW_COUNT:    return parse_count();
        case TokenType::KW_SHOW:     return parse_show();
        case TokenType::KW_EXPLAIN:  return parse_explain();
        case TokenType::KW_BEGIN: {
            consume();
            QueryNode n;
            n.type = QueryType::BEGIN_BATCH;
            return n;
        }
        case TokenType::KW_COMMIT: {
            consume();
            QueryNode n;
            n.type = QueryType::COMMIT_BATCH;
            return n;
        }
        case TokenType::KW_HELP: {
            consume();
            QueryNode n;
            n.type = QueryType::HELP;
            return n;
        }
        case TokenType::KW_CLEAR: {
            consume();
            QueryNode n;
            n.type = QueryType::CLEAR;
            return n;
        }
        case TokenType::KW_EXIT:
        case TokenType::KW_QUIT: {
            consume();
            QueryNode n;
            n.type = QueryType::EXIT_CMD;
            return n;
        }
        default: {
            consume();
            error_ = "Unknown command: '" + first.text + "'. Type HELP for usage.";
            QueryNode n;
            n.type = QueryType::UNKNOWN;
            return n;
        }
    }
}

QueryNode QueryParser::parse_put() {
    consume(); // consume PUT
    QueryNode n;
    n.type = QueryType::PUT;
    n.key = read_string_value("key");
    if (error_.empty())
        n.value = read_string_value("value");
    return n;
}

QueryNode QueryParser::parse_get() {
    consume(); // consume GET
    QueryNode n;
    n.type = QueryType::GET;
    n.key = read_string_value("key");
    return n;
}

QueryNode QueryParser::parse_delete() {
    consume(); // consume DELETE
    QueryNode n;
    n.type = QueryType::DELETE_OP;
    n.key = read_string_value("key");
    return n;
}

QueryNode QueryParser::parse_exists() {
    consume(); // consume EXISTS
    QueryNode n;
    n.type = QueryType::EXISTS;
    n.key = read_string_value("key");
    return n;
}

QueryNode QueryParser::parse_scan() {
    consume(); // consume SCAN
    QueryNode n;
    Token next = peek();

    if (next.type == TokenType::KW_ALL) {
        consume();
        n.type = QueryType::SCAN_ALL;
        n.limit = try_parse_limit();
    } else if (next.type == TokenType::KW_PREFIX) {
        consume();
        n.type = QueryType::SCAN_PREFIX;
        n.prefix = read_string_value("prefix");
        if (error_.empty())
            n.limit = try_parse_limit();
    } else if (next.type == TokenType::KW_RANGE) {
        consume();
        n.type = QueryType::SCAN_RANGE;
        n.start_key = read_string_value("start_key");
        if (error_.empty()) {
            if (peek().type == TokenType::KW_TO)
                consume();
            n.end_key = read_string_value("end_key");
        }
        if (error_.empty())
            n.limit = try_parse_limit();
    } else {
        // Default: SCAN ALL
        n.type = QueryType::SCAN_ALL;
        n.limit = try_parse_limit();
    }
    return n;
}

QueryNode QueryParser::parse_keys() {
    consume(); // consume KEYS
    QueryNode n;
    Token next = peek();

    if (next.type == TokenType::KW_PREFIX) {
        consume();
        n.type = QueryType::KEYS_PREFIX;
        n.prefix = read_string_value("prefix");
        if (error_.empty())
            n.limit = try_parse_limit();
    } else if (next.type == TokenType::KW_RANGE) {
        consume();
        n.type = QueryType::KEYS_RANGE;
        n.start_key = read_string_value("start_key");
        if (error_.empty()) {
            if (peek().type == TokenType::KW_TO)
                consume();
            n.end_key = read_string_value("end_key");
        }
        if (error_.empty())
            n.limit = try_parse_limit();
    } else {
        n.type = QueryType::KEYS_ALL;
        if (next.type == TokenType::KW_ALL)
            consume();
        n.limit = try_parse_limit();
    }
    return n;
}

QueryNode QueryParser::parse_count() {
    consume(); // consume COUNT
    QueryNode n;
    Token next = peek();

    if (next.type == TokenType::KW_PREFIX) {
        consume();
        n.type = QueryType::COUNT_PREFIX;
        n.prefix = read_string_value("prefix");
    } else {
        n.type = QueryType::COUNT_ALL;
        if (next.type == TokenType::KW_ALL)
            consume();
    }
    return n;
}

QueryNode QueryParser::parse_show() {
    consume(); // consume SHOW
    Token next = consume();

    QueryNode n;
    if (next.type == TokenType::KW_STATS) {
        n.type = QueryType::SHOW_STATS;
    } else if (next.type == TokenType::KW_TABLES) {
        n.type = QueryType::SHOW_TABLES;
    } else if (next.type == TokenType::KW_CONFIG) {
        n.type = QueryType::SHOW_CONFIG;
    } else {
        error_ = "Expected STATS, TABLES, or CONFIG after SHOW";
        n.type = QueryType::UNKNOWN;
    }
    return n;
}

QueryNode QueryParser::parse_explain() {
    consume(); // consume EXPLAIN
    QueryNode n;
    n.type = QueryType::EXPLAIN;
    QueryNode* inner_query = new QueryNode(parse_query());
    n.inner = inner_query;
    return n;
}

} // namespace lsm
