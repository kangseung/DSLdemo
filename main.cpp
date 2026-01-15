#include <atomic>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#define WRITE_BARRIER() std::atomic_thread_fence(std::memory_order_release)
#define READ_BARRIER() std::atomic_thread_fence(std::memory_order_acquire)

static constexpr int INDENT_WIDTH = 4;

enum class ValueType {
    NUMBER,
    LIST
};

struct alignas(64) Value {
    ValueType m_type = ValueType::NUMBER;
    double m_number = 0.0;
    std::vector<double> m_list;

    static Value make_number(double v) {
        Value out;
        out.m_type = ValueType::NUMBER;
        out.m_number = v;
        return out;
    }

    static Value make_list() {
        Value out;
        out.m_type = ValueType::LIST;
        out.m_list.clear();
        return out;
    }
};

enum class TokenType {
    NUMBER,
    IDENT,
    OP,
    LPAREN,
    RPAREN,
    LBRACKET,
    RBRACKET,
    COMMA,
    END
};

struct Token {
    TokenType m_type = TokenType::END;
    std::string m_text;
};

enum class ExprType {
    NUMBER,
    VARIABLE,
    BINARY,
    UNARY,
    INDEX,
    CALL,
    EMPTY_LIST
};

struct Expression {
    ExprType m_type = ExprType::NUMBER;
    double m_number = 0.0;
    std::string m_name;
    std::string m_op;
    std::unique_ptr<Expression> m_left;
    std::unique_ptr<Expression> m_right;
    std::vector<std::unique_ptr<Expression>> m_args;
};

enum class StmtType {
    ASSIGN,
    RETURN,
    FOR,
    IF,
    CALL
};

struct Statement {
    StmtType m_type = StmtType::ASSIGN;
    std::string m_name;
    std::unique_ptr<Expression> m_expr;
    std::vector<std::unique_ptr<Expression>> m_expr_list;
    std::unique_ptr<Expression> m_range_start;
    std::unique_ptr<Expression> m_range_end;
    std::vector<Statement> m_body;
    std::vector<Statement> m_else_body;
};

struct FunctionDef {
    std::vector<std::string> m_params;
    std::vector<Statement> m_body;
};

struct Line {
    int m_indent = 0;
    int m_line_no = 0;
    std::string m_text;
};

static std::string ltrim(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) {
        ++i;
    }
    return s.substr(i);
}

static std::string rtrim(const std::string& s) {
    if (s.empty()) {
        return s;
    }
    size_t i = s.size() - 1;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) {
        if (i == 0) {
            return "";
        }
        --i;
    }
    return s.substr(0, i + 1);
}

static std::string trim(const std::string& s) {
    return rtrim(ltrim(s));
}

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

static bool is_identifier(const std::string& s) {
    if (s.empty()) {
        return false;
    }
    if (!std::isalpha(static_cast<unsigned char>(s[0])) && s[0] != '_') {
        return false;
    }
    for (size_t i = 1; i < s.size(); ++i) {
        if (!std::isalnum(static_cast<unsigned char>(s[i])) && s[i] != '_') {
            return false;
        }
    }
    return true;
}

static std::vector<std::string> split_top_level_commas(const std::string& s) {
    std::vector<std::string> parts;
    int depth = 0;
    size_t start = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '(' || c == '[') {
            ++depth;
        } else if (c == ')' || c == ']') {
            --depth;
        } else if (c == ',' && depth == 0) {
            parts.push_back(trim(s.substr(start, i - start)));
            start = i + 1;
        }
    }
    parts.push_back(trim(s.substr(start)));
    return parts;
}

static std::vector<Token> tokenize_expr(const std::string& expr) {
    std::vector<Token> tokens;
    size_t i = 0;
    while (i < expr.size()) {
        char c = expr[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') {
            const char* start = expr.c_str() + i;
            char* end_ptr = nullptr;
            std::strtod(start, &end_ptr);
            size_t len = static_cast<size_t>(end_ptr - start);
            tokens.push_back({TokenType::NUMBER, expr.substr(i, len)});
            i += len;
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            size_t j = i + 1;
            while (j < expr.size()) {
                char cj = expr[j];
                if (!std::isalnum(static_cast<unsigned char>(cj)) && cj != '_') {
                    break;
                }
                ++j;
            }
            tokens.push_back({TokenType::IDENT, expr.substr(i, j - i)});
            i = j;
            continue;
        }
        if (c == '(') {
            tokens.push_back({TokenType::LPAREN, "("});
            ++i;
            continue;
        }
        if (c == ')') {
            tokens.push_back({TokenType::RPAREN, ")"});
            ++i;
            continue;
        }
        if (c == '[') {
            tokens.push_back({TokenType::LBRACKET, "["});
            ++i;
            continue;
        }
        if (c == ']') {
            tokens.push_back({TokenType::RBRACKET, "]"});
            ++i;
            continue;
        }
        if (c == ',') {
            tokens.push_back({TokenType::COMMA, ","});
            ++i;
            continue;
        }
        if (c == '<' || c == '>' || c == '=' || c == '!') {
            if (i + 1 < expr.size() && expr[i + 1] == '=') {
                tokens.push_back({TokenType::OP, expr.substr(i, 2)});
                i += 2;
                continue;
            }
            tokens.push_back({TokenType::OP, expr.substr(i, 1)});
            ++i;
            continue;
        }
        if (c == '+' || c == '-' || c == '*' || c == '/') {
            tokens.push_back({TokenType::OP, expr.substr(i, 1)});
            ++i;
            continue;
        }
        ++i;
    }
    tokens.push_back({TokenType::END, ""});
    return tokens;
}

class ExprParser {
public:
    explicit ExprParser(const std::string& expr_text)
        : m_tokens(tokenize_expr(expr_text)), m_pos(0) {}

    std::unique_ptr<Expression> parse_expression() {
        return parse_compare();
    }

private:
    std::vector<Token> m_tokens;
    size_t m_pos;

    const Token& peek() const {
        return m_tokens[m_pos];
    }

    const Token& previous() const {
        return m_tokens[m_pos - 1];
    }

    bool match(TokenType type) {
        if (peek().m_type == type) {
            ++m_pos;
            return true;
        }
        return false;
    }

    bool match_op(const std::string& op) {
        if (peek().m_type == TokenType::OP && peek().m_text == op) {
            ++m_pos;
            return true;
        }
        return false;
    }

    std::unique_ptr<Expression> parse_compare() {
        auto expr = parse_add();
        while (peek().m_type == TokenType::OP) {
            std::string op = peek().m_text;
            if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=") {
                ++m_pos;
                auto right = parse_add();
                auto node = std::make_unique<Expression>();
                node->m_type = ExprType::BINARY;
                node->m_op = op;
                node->m_left = std::move(expr);
                node->m_right = std::move(right);
                expr = std::move(node);
            } else {
                break;
            }
        }
        return expr;
    }

    std::unique_ptr<Expression> parse_add() {
        auto expr = parse_mul();
        while (peek().m_type == TokenType::OP && (peek().m_text == "+" || peek().m_text == "-")) {
            std::string op = peek().m_text;
            ++m_pos;
            auto right = parse_mul();
            auto node = std::make_unique<Expression>();
            node->m_type = ExprType::BINARY;
            node->m_op = op;
            node->m_left = std::move(expr);
            node->m_right = std::move(right);
            expr = std::move(node);
        }
        return expr;
    }

    std::unique_ptr<Expression> parse_mul() {
        auto expr = parse_unary();
        while (peek().m_type == TokenType::OP && (peek().m_text == "*" || peek().m_text == "/")) {
            std::string op = peek().m_text;
            ++m_pos;
            auto right = parse_unary();
            auto node = std::make_unique<Expression>();
            node->m_type = ExprType::BINARY;
            node->m_op = op;
            node->m_left = std::move(expr);
            node->m_right = std::move(right);
            expr = std::move(node);
        }
        return expr;
    }

    std::unique_ptr<Expression> parse_unary() {
        if (match_op("-") || match_op("+")) {
            std::string op = previous().m_text;
            auto right = parse_unary();
            auto node = std::make_unique<Expression>();
            node->m_type = ExprType::UNARY;
            node->m_op = op;
            node->m_right = std::move(right);
            return node;
        }
        return parse_postfix();
    }

    std::unique_ptr<Expression> parse_postfix() {
        auto expr = parse_primary();
        while (true) {
            if (match(TokenType::LBRACKET)) {
                auto index_expr = parse_expression();
                match(TokenType::RBRACKET);
                auto node = std::make_unique<Expression>();
                node->m_type = ExprType::INDEX;
                node->m_left = std::move(expr);
                node->m_right = std::move(index_expr);
                expr = std::move(node);
                continue;
            }
            if (match(TokenType::LPAREN)) {
                std::vector<std::unique_ptr<Expression>> args;
                if (!match(TokenType::RPAREN)) {
                    while (true) {
                        args.push_back(parse_expression());
                        if (match(TokenType::COMMA)) {
                            continue;
                        }
                        match(TokenType::RPAREN);
                        break;
                    }
                }
                auto node = std::make_unique<Expression>();
                node->m_type = ExprType::CALL;
                node->m_left = std::move(expr);
                node->m_args = std::move(args);
                expr = std::move(node);
                continue;
            }
            break;
        }
        return expr;
    }

    std::unique_ptr<Expression> parse_primary() {
        if (match(TokenType::NUMBER)) {
            auto node = std::make_unique<Expression>();
            node->m_type = ExprType::NUMBER;
            node->m_number = std::strtod(previous().m_text.c_str(), nullptr);
            return node;
        }
        if (match(TokenType::IDENT)) {
            auto node = std::make_unique<Expression>();
            node->m_type = ExprType::VARIABLE;
            node->m_name = previous().m_text;
            return node;
        }
        if (match(TokenType::LBRACKET)) {
            match(TokenType::RBRACKET);
            auto node = std::make_unique<Expression>();
            node->m_type = ExprType::EMPTY_LIST;
            return node;
        }
        if (match(TokenType::LPAREN)) {
            auto expr = parse_expression();
            match(TokenType::RPAREN);
            return expr;
        }
        auto node = std::make_unique<Expression>();
        node->m_type = ExprType::NUMBER;
        node->m_number = 0.0;
        return node;
    }
};

class DslParser {
public:
    bool parse_script(const std::string& script_text, std::unordered_map<std::string, FunctionDef>& out_funcs) {
        std::vector<Line> lines = preprocess_lines(script_text);
        size_t index = 0;
        while (index < lines.size()) {
            const Line& line = lines[index];
            if (!starts_with(line.m_text, "def ")) {
                std::cerr << "parse error at line " << line.m_line_no << ": expected def\n";
                return false;
            }
            FunctionDef def;
            std::string func_name;
            if (!parse_def_header(line, func_name, def.m_params)) {
                std::cerr << "parse error at line " << line.m_line_no << ": bad def header\n";
                return false;
            }
            ++index;
            def.m_body = parse_block(lines, index, line.m_indent + INDENT_WIDTH);
            out_funcs[func_name] = std::move(def);
        }
        return true;
    }

private:
    static std::vector<Line> preprocess_lines(const std::string& script_text) {
        std::vector<Line> lines;
        std::istringstream in(script_text);
        std::string raw;
        int line_no = 0;
        while (std::getline(in, raw)) {
            ++line_no;
            if (!raw.empty() && raw.back() == '\r') {
                raw.pop_back();
            }
            size_t pos = 0;
            while (pos < raw.size() && raw[pos] == ' ') {
                ++pos;
            }
            std::string trimmed = trim(raw.substr(pos));
            if (trimmed.empty() || trimmed[0] == '#') {
                continue;
            }
            Line line;
            line.m_indent = static_cast<int>(pos);
            line.m_line_no = line_no;
            line.m_text = trimmed;
            lines.push_back(line);
        }
        return lines;
    }

    static bool parse_def_header(const Line& line, std::string& name, std::vector<std::string>& params) {
        std::string text = line.m_text;
        if (text.back() != ':') {
            return false;
        }
        text.pop_back();
        text = trim(text.substr(4));
        size_t lp = text.find('(');
        size_t rp = text.rfind(')');
        if (lp == std::string::npos || rp == std::string::npos || rp <= lp) {
            return false;
        }
        name = trim(text.substr(0, lp));
        std::string param_text = trim(text.substr(lp + 1, rp - lp - 1));
        if (!param_text.empty()) {
            auto parts = split_top_level_commas(param_text);
            for (const auto& p : parts) {
                std::string t = trim(p);
                if (!t.empty()) {
                    params.push_back(t);
                }
            }
        }
        return is_identifier(name);
    }

    static int find_assignment(const std::string& text) {
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '=') {
                if (i > 0) {
                    char prev = text[i - 1];
                    if (prev == '=' || prev == '!' || prev == '<' || prev == '>') {
                        continue;
                    }
                }
                if (i + 1 < text.size() && text[i + 1] == '=') {
                    continue;
                }
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    static std::vector<Statement> parse_block(const std::vector<Line>& lines, size_t& index, int indent) {
        std::vector<Statement> out;
        while (index < lines.size()) {
            const Line& line = lines[index];
            if (line.m_indent < indent) {
                break;
            }
            if (line.m_indent > indent) {
                std::cerr << "parse error at line " << line.m_line_no << ": unexpected indent\n";
                break;
            }
            Statement stmt;
            if (starts_with(line.m_text, "for ")) {
                stmt.m_type = StmtType::FOR;
                parse_for(line.m_text, stmt);
                ++index;
                stmt.m_body = parse_block(lines, index, indent + INDENT_WIDTH);
                out.push_back(std::move(stmt));
                continue;
            }
            if (starts_with(line.m_text, "if ")) {
                stmt.m_type = StmtType::IF;
                stmt.m_expr = parse_if_condition(line.m_text);
                ++index;
                stmt.m_body = parse_block(lines, index, indent + INDENT_WIDTH);
                if (index < lines.size() && lines[index].m_indent == indent && lines[index].m_text == "else:") {
                    ++index;
                    stmt.m_else_body = parse_block(lines, index, indent + INDENT_WIDTH);
                }
                out.push_back(std::move(stmt));
                continue;
            }
            if (starts_with(line.m_text, "return")) {
                stmt.m_type = StmtType::RETURN;
                std::string rest = trim(line.m_text.substr(6));
                if (!rest.empty()) {
                    auto parts = split_top_level_commas(rest);
                    for (const auto& p : parts) {
                        ExprParser parser(p);
                        stmt.m_expr_list.push_back(parser.parse_expression());
                    }
                }
                ++index;
                out.push_back(std::move(stmt));
                continue;
            }
            if (starts_with(line.m_text, "append(") && line.m_text.back() == ')') {
                stmt.m_type = StmtType::CALL;
                std::string inner = line.m_text.substr(7, line.m_text.size() - 8);
                auto parts = split_top_level_commas(inner);
                if (parts.size() >= 1) {
                    stmt.m_name = trim(parts[0]);
                }
                if (parts.size() >= 2) {
                    ExprParser parser(parts[1]);
                    stmt.m_expr_list.push_back(parser.parse_expression());
                }
                ++index;
                out.push_back(std::move(stmt));
                continue;
            }
            int eq = find_assignment(line.m_text);
            if (eq >= 0) {
                stmt.m_type = StmtType::ASSIGN;
                stmt.m_name = trim(line.m_text.substr(0, eq));
                std::string expr_text = trim(line.m_text.substr(eq + 1));
                ExprParser parser(expr_text);
                stmt.m_expr = parser.parse_expression();
                ++index;
                out.push_back(std::move(stmt));
                continue;
            }
            ++index;
        }
        return out;
    }

    static void parse_for(const std::string& text, Statement& stmt) {
        std::string line = text;
        if (line.back() == ':') {
            line.pop_back();
        }
        line = trim(line.substr(4));
        std::string key = " in range(";
        size_t pos = line.find(key);
        if (pos == std::string::npos) {
            return;
        }
        std::string var = trim(line.substr(0, pos));
        std::string args_text = line.substr(pos + key.size());
        if (!args_text.empty() && args_text.back() == ')') {
            args_text.pop_back();
        }
        auto parts = split_top_level_commas(args_text);
        stmt.m_name = var;
        if (parts.size() == 1) {
            ExprParser parser_end(parts[0]);
            stmt.m_range_start = std::make_unique<Expression>();
            stmt.m_range_start->m_type = ExprType::NUMBER;
            stmt.m_range_start->m_number = 0.0;
            stmt.m_range_end = parser_end.parse_expression();
            return;
        }
        if (parts.size() >= 2) {
            ExprParser parser_start(parts[0]);
            ExprParser parser_end(parts[1]);
            stmt.m_range_start = parser_start.parse_expression();
            stmt.m_range_end = parser_end.parse_expression();
        }
    }

    static std::unique_ptr<Expression> parse_if_condition(const std::string& text) {
        std::string line = text;
        if (line.back() == ':') {
            line.pop_back();
        }
        line = trim(line.substr(2));
        ExprParser parser(line);
        return parser.parse_expression();
    }
};

class Environment {
public:
    explicit Environment(std::unordered_map<std::string, Value>* globals)
        : m_globals(globals) {}

    Value get_variable(const std::string& name) const {
        READ_BARRIER();
        auto it = m_locals.find(name);
        if (it != m_locals.end()) {
            READ_BARRIER();
            return it->second;
        }
        if (m_globals != nullptr) {
            auto git = m_globals->find(name);
            if (git != m_globals->end()) {
                READ_BARRIER();
                return git->second;
            }
        }
        READ_BARRIER();
        return Value::make_number(0.0);
    }

    void set_variable(const std::string& name, const Value& value) {
        WRITE_BARRIER();
        m_locals[name] = value;
        WRITE_BARRIER();
    }

    std::vector<double>* get_list_ref(const std::string& name) {
        READ_BARRIER();
        auto it = m_locals.find(name);
        if (it != m_locals.end() && it->second.m_type == ValueType::LIST) {
            READ_BARRIER();
            return &it->second.m_list;
        }
        if (m_globals != nullptr) {
            auto git = m_globals->find(name);
            if (git != m_globals->end() && git->second.m_type == ValueType::LIST) {
                READ_BARRIER();
                return &git->second.m_list;
            }
        }
        READ_BARRIER();
        return nullptr;
    }

private:
    std::unordered_map<std::string, Value> m_locals;
    std::unordered_map<std::string, Value>* m_globals = nullptr;
};

class DslInterpreter {
public:
    bool load_script(const std::string& script_text) {
        DslParser parser;
        return parser.parse_script(script_text, m_functions);
    }

    void set_global(const std::string& name, const Value& value) {
        WRITE_BARRIER();
        m_globals[name] = value;
        WRITE_BARRIER();
    }

    std::vector<Value> execute_function(const std::string& name, const std::vector<Value>& args) {
        std::vector<Value> outputs;
        auto it = m_functions.find(name);
        if (it == m_functions.end()) {
            return outputs;
        }
        Environment env(&m_globals);
        const FunctionDef& def = it->second;
        for (size_t i = 0; i < def.m_params.size() && i < args.size(); ++i) {
            env.set_variable(def.m_params[i], args[i]);
        }
        execute_block(def.m_body, env, outputs);
        return outputs;
    }

private:
    std::unordered_map<std::string, FunctionDef> m_functions;
    std::unordered_map<std::string, Value> m_globals;

    static bool execute_block(const std::vector<Statement>& body, Environment& env, std::vector<Value>& outputs) {
        for (const auto& stmt : body) {
            if (execute_statement(stmt, env, outputs)) {
                return true;
            }
        }
        return false;
    }

    static bool execute_statement(const Statement& stmt, Environment& env, std::vector<Value>& outputs) {
        if (stmt.m_type == StmtType::ASSIGN) {
            Value v = eval_expr(stmt.m_expr.get(), env);
            env.set_variable(stmt.m_name, v);
            return false;
        }
        if (stmt.m_type == StmtType::RETURN) {
            outputs.clear();
            for (const auto& expr : stmt.m_expr_list) {
                outputs.push_back(eval_expr(expr.get(), env));
            }
            return true;
        }
        if (stmt.m_type == StmtType::FOR) {
            Value start_v = eval_expr(stmt.m_range_start.get(), env);
            Value end_v = eval_expr(stmt.m_range_end.get(), env);
            int start_i = static_cast<int>(start_v.m_number);
            int end_i = static_cast<int>(end_v.m_number);
            for (int i = start_i; i < end_i; ++i) {
                env.set_variable(stmt.m_name, Value::make_number(static_cast<double>(i)));
                if (execute_block(stmt.m_body, env, outputs)) {
                    return true;
                }
            }
            return false;
        }
        if (stmt.m_type == StmtType::IF) {
            Value cond = eval_expr(stmt.m_expr.get(), env);
            if (cond.m_number != 0.0) {
                if (execute_block(stmt.m_body, env, outputs)) {
                    return true;
                }
            } else {
                if (execute_block(stmt.m_else_body, env, outputs)) {
                    return true;
                }
            }
            return false;
        }
        if (stmt.m_type == StmtType::CALL) {
            if (!stmt.m_name.empty() && !stmt.m_expr_list.empty()) {
                std::vector<double>* list_ref = env.get_list_ref(stmt.m_name);
                if (list_ref != nullptr && !stmt.m_expr_list.empty()) {
                    Value v = eval_expr(stmt.m_expr_list[0].get(), env);
                    list_ref->push_back(v.m_number);
                }
            }
            return false;
        }
        return false;
    }

    static Value eval_expr(const Expression* expr, Environment& env) {
        if (expr == nullptr) {
            return Value::make_number(0.0);
        }
        if (expr->m_type == ExprType::NUMBER) {
            return Value::make_number(expr->m_number);
        }
        if (expr->m_type == ExprType::VARIABLE) {
            return env.get_variable(expr->m_name);
        }
        if (expr->m_type == ExprType::EMPTY_LIST) {
            return Value::make_list();
        }
        if (expr->m_type == ExprType::UNARY) {
            Value right = eval_expr(expr->m_right.get(), env);
            if (expr->m_op == "-") {
                return Value::make_number(-right.m_number);
            }
            return Value::make_number(right.m_number);
        }
        if (expr->m_type == ExprType::BINARY) {
            Value left = eval_expr(expr->m_left.get(), env);
            Value right = eval_expr(expr->m_right.get(), env);
            if (expr->m_op == "+") {
                return Value::make_number(left.m_number + right.m_number);
            }
            if (expr->m_op == "-") {
                return Value::make_number(left.m_number - right.m_number);
            }
            if (expr->m_op == "*") {
                return Value::make_number(left.m_number * right.m_number);
            }
            if (expr->m_op == "/") {
                if (right.m_number == 0.0) {
                    return Value::make_number(0.0);
                }
                return Value::make_number(left.m_number / right.m_number);
            }
            if (expr->m_op == "<") {
                return Value::make_number(left.m_number < right.m_number ? 1.0 : 0.0);
            }
            if (expr->m_op == "<=") {
                return Value::make_number(left.m_number <= right.m_number ? 1.0 : 0.0);
            }
            if (expr->m_op == ">") {
                return Value::make_number(left.m_number > right.m_number ? 1.0 : 0.0);
            }
            if (expr->m_op == ">=") {
                return Value::make_number(left.m_number >= right.m_number ? 1.0 : 0.0);
            }
            if (expr->m_op == "==") {
                return Value::make_number(left.m_number == right.m_number ? 1.0 : 0.0);
            }
            if (expr->m_op == "!=") {
                return Value::make_number(left.m_number != right.m_number ? 1.0 : 0.0);
            }
            return Value::make_number(0.0);
        }
        if (expr->m_type == ExprType::INDEX) {
            Value list_v = eval_expr(expr->m_left.get(), env);
            Value idx_v = eval_expr(expr->m_right.get(), env);
            if (list_v.m_type != ValueType::LIST) {
                return Value::make_number(0.0);
            }
            int idx = static_cast<int>(idx_v.m_number);
            if (idx < 0 || static_cast<size_t>(idx) >= list_v.m_list.size()) {
                return Value::make_number(0.0);
            }
            return Value::make_number(list_v.m_list[static_cast<size_t>(idx)]);
        }
        if (expr->m_type == ExprType::CALL) {
            if (expr->m_left != nullptr && expr->m_left->m_type == ExprType::VARIABLE && expr->m_left->m_name == "len") {
                if (!expr->m_args.empty()) {
                    Value v = eval_expr(expr->m_args[0].get(), env);
                    if (v.m_type == ValueType::LIST) {
                        return Value::make_number(static_cast<double>(v.m_list.size()));
                    }
                }
                return Value::make_number(0.0);
            }
            return Value::make_number(0.0);
        }
        return Value::make_number(0.0);
    }
};

static std::string read_file(const std::string& path) {
    std::ifstream in(path.c_str());
    if (!in.is_open()) {
        return "";
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

int main() {
    std::string script_text = read_file("dsl_script.dsl");
    if (script_text.empty()) {
        std::cerr << "script load failed\n";
        return 1;
    }

    DslInterpreter interpreter;
    if (!interpreter.load_script(script_text)) {
        std::cerr << "script parse failed\n";
        return 1;
    }

    std::vector<double> data;
    for (int i = 0; i < 10; ++i) {
        data.push_back(10.0 + static_cast<double>(i));
    }

    Value data_value = Value::make_list();
    data_value.m_list = data;
    interpreter.set_global("data", data_value);

    std::vector<Value> sma_out = interpreter.execute_function("sma", {Value::make_number(3.0)});
    std::vector<Value> kdj_out = interpreter.execute_function("kdj", {Value::make_number(3.0)});

    std::vector<double> sma_vec;
    std::vector<double> k_vec;
    std::vector<double> d_vec;
    std::vector<double> j_vec;

    if (!sma_out.empty() && sma_out[0].m_type == ValueType::LIST) {
        sma_vec = sma_out[0].m_list;
    }
    if (kdj_out.size() >= 3) {
        if (kdj_out[0].m_type == ValueType::LIST) {
            k_vec = kdj_out[0].m_list;
        }
        if (kdj_out[1].m_type == ValueType::LIST) {
            d_vec = kdj_out[1].m_list;
        }
        if (kdj_out[2].m_type == ValueType::LIST) {
            j_vec = kdj_out[2].m_list;
        }
    }

    std::cout << "index,price,sma,k,d,j\n";
    size_t count = data.size();
    for (size_t i = 0; i < count; ++i) {
        double sma_v = i < sma_vec.size() ? sma_vec[i] : 0.0;
        double k_v = i < k_vec.size() ? k_vec[i] : 0.0;
        double d_v = i < d_vec.size() ? d_vec[i] : 0.0;
        double j_v = i < j_vec.size() ? j_vec[i] : 0.0;
        std::cout << i << "," << data[i] << "," << sma_v << "," << k_v << "," << d_v << "," << j_v << "\n";
    }

    return 0;
}
