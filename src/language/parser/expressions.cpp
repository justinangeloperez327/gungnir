#include "internal.hpp"

namespace gungnir::language {

Expression Parser::parse_expression(std::size_t first, std::size_t last) {
    std::vector<std::size_t> significant;
    for (auto i = first; i <= last; ++i) {
        if (!tokens_[i].trivia()) significant.push_back(i);
    }
    const auto value = [&](std::size_t i) -> const std::string& {
        return tokens_[significant[i]].lexeme;
    };
    const auto error = [&](std::size_t i, std::string message,
                           std::string code = "GNR1010") {
        const auto& token = tokens_[significant[i]];
        result_.diagnostics.push_back(Diagnostic{
            DiagnosticLevel::error,
            SourceLocation{source_name_, token.line, token.column},
            std::move(message), std::move(code), {}
        });
    };
    const auto make = [&](std::size_t begin, std::size_t end,
                          ExpressionKind kind, std::string text = {}) {
        const auto& start = tokens_[significant[begin]];
        const auto& finish = tokens_[significant[end - 1]];
        return Expression{SourceSpan{start.offset,
                          finish.offset + finish.lexeme.size(),
                          start.line, start.column}, kind, std::move(text), {}};
    };
    const auto precedence = [](std::string_view op) {
        if (op == "=") return 1;
        if (op == "||") return 2;
        if (op == "&&") return 3;
        if (op == "==" || op == "!=") return 4;
        if (op == "<" || op == ">" || op == "<=" || op == ">=") return 5;
        if (op == "+" || op == "-") return 6;
        if (op == "*" || op == "/" || op == "%") return 7;
        return 0;
    };
    std::vector<std::string_view> delimiters;
    for (std::size_t i = 0; i < significant.size(); ++i) {
        const auto& symbol = value(i);
        if (symbol == "(" || symbol == "[" || symbol == "{") {
            delimiters.push_back(symbol);
        } else if (symbol == ")" || symbol == "]" || symbol == "}") {
            const bool matches = !delimiters.empty() &&
                ((delimiters.back() == "(" && symbol == ")") ||
                 (delimiters.back() == "[" && symbol == "]") ||
                 (delimiters.back() == "{" && symbol == "}"));
            if (!matches) {
                error(i, "Unexpected closing delimiter", "GNR1011");
                break;
            }
            delimiters.pop_back();
        }
    }
    if (!delimiters.empty())
        error(0, "Expression has an unclosed delimiter", "GNR1011");
    if (significant.size() > 1) {
        const auto last_index = significant.size() - 1;
        const auto& tail = value(last_index);
        const bool postfix = last_index > 0 &&
            tokens_[significant[last_index - 1]].offset +
                tokens_[significant[last_index - 1]].lexeme.size() ==
                tokens_[significant[last_index]].offset &&
            ((tail == "+" && value(last_index - 1) == "+") ||
             (tail == "-" && value(last_index - 1) == "-"));
        if (!postfix && (tail == "=" || tail == "+" || tail == "-" ||
                         tail == "*" || tail == "/" || tail == "%" ||
                         tail == "&" || tail == "|" || tail == "!"))
            error(last_index, "Operator is missing its right operand", "GNR1012");
    }
    std::function<Expression(std::size_t, std::size_t)> parse =
        [&](std::size_t begin, std::size_t end) -> Expression {
        auto raw = make(begin, end, ExpressionKind::raw, value(begin));
        if (begin + 1 == end) {
            const auto& token = tokens_[significant[begin]];
            if (!token.word() && token.kind != TokenKind::string_literal &&
                token.kind != TokenKind::number &&
                token.kind != TokenKind::character_literal)
                error(begin, "Expected an expression");
            raw.kind = token.kind == TokenKind::string_literal ||
                       token.kind == TokenKind::number || value(begin) == "true" ||
                       value(begin) == "false" || value(begin) == "null"
                       ? ExpressionKind::literal : token.word()
                       ? ExpressionKind::name : ExpressionKind::raw;
            return raw;
        }
        // Split at the weakest operator outside nested delimiters.
        std::size_t split = end;
        std::size_t split_width = 1;
        std::string split_operator;
        int weakest = 8;
        int parens = 0, brackets = 0, braces = 0;
        for (auto i = begin; i < end; ++i) {
            std::string op = value(i);
            if (op == "(") ++parens;
            else if (op == ")") --parens;
            else if (op == "[") ++brackets;
            else if (op == "]") --brackets;
            else if (op == "{") ++braces;
            else if (op == "}") --braces;
            if (parens || brackets || braces || i == begin || i + 1 == end)
                continue;
            std::size_t width = 1;
            if (i + 1 < end &&
                tokens_[significant[i]].offset + tokens_[significant[i]].lexeme.size() ==
                    tokens_[significant[i + 1]].offset) {
                const auto combined = op + value(i + 1);
                if (combined == "&&" || combined == "||" || combined == "==" ||
                    combined == "!=" || combined == "<=" || combined == ">=" ||
                    combined == "->" || combined == "::" ||
                    combined == "++" || combined == "--") {
                    op = combined;
                    width = 2;
                }
            }
            const int rank = precedence(op);
            if (rank && i + width < end &&
                (rank < weakest || (rank == weakest && rank != 1))) {
                weakest = rank;
                split = i;
                split_width = width;
                split_operator = op;
            }
            i += width - 1;
        }
        if (split != end) {
            auto result = make(begin, end, ExpressionKind::binary, split_operator);
            result.arguments.push_back(parse(begin, split));
            result.arguments.push_back(parse(split + split_width, end));
            return result;
        }
        if (value(begin) == "!" || value(begin) == "-" || value(begin) == "+" ||
            value(begin) == "await") {
            auto result = make(begin, end, ExpressionKind::unary, value(begin));
            result.arguments.push_back(parse(begin + 1, end));
            return result;
        }
        if (value(begin) == "(" && value(end - 1) == ")" &&
            matching_symbol(significant[begin], "(", ")") == significant[end - 1]) {
            auto result = make(begin, end, ExpressionKind::group);
            if (begin + 2 < end) result.arguments.push_back(parse(begin + 1, end - 1));
            return result;
        }
        if (value(begin) == "{" && value(end - 1) == "}" &&
            matching_symbol(significant[begin], "{", "}") == significant[end - 1]) {
            auto result = make(begin, end, ExpressionKind::object);
            auto start = begin + 1;
            int depth = 0;
            const auto append_entry = [&](std::size_t finish) {
                if (start >= finish) {
                    if (finish < end - 1)
                        error(finish, "Object entry is missing a key and value");
                    return;
                }
                for (auto colon = start + 1; colon + 1 < finish; ++colon) {
                    if (value(colon) != ":") continue;
                    auto entry = make(start, finish, ExpressionKind::entry);
                    entry.arguments.push_back(parse(start, colon));
                    entry.arguments.push_back(parse(colon + 1, finish));
                    result.arguments.push_back(std::move(entry));
                    return;
                }
                error(start, "Object entry requires a key, ':' and value");
                result.kind = ExpressionKind::raw;
                result.arguments.clear();
            };
            for (auto i = start; i < end - 1; ++i) {
                if (value(i) == "(" || value(i) == "[" || value(i) == "{") ++depth;
                else if (value(i) == ")" || value(i) == "]" || value(i) == "}") --depth;
                if (value(i) == "," && depth == 0) {
                    append_entry(i);
                    start = i + 1;
                }
            }
            append_entry(end - 1);
            return result;
        }
        if (value(begin) == "[" && value(end - 1) == "]" &&
            matching_symbol(significant[begin], "[", "]") == significant[end - 1]) {
            auto result = make(begin, end, ExpressionKind::list);
            auto start = begin + 1;
            int depth = 0;
            for (auto i = start; i < end - 1; ++i) {
                if (value(i) == "(" || value(i) == "[" || value(i) == "{") ++depth;
                else if (value(i) == ")" || value(i) == "]" || value(i) == "}") --depth;
                if (value(i) == "," && depth == 0) {
                    if (start < i) result.arguments.push_back(parse(start, i));
                    else error(i, "List element is missing");
                    start = i + 1;
                }
            }
            if (start < end - 1) result.arguments.push_back(parse(start, end - 1));
            return result;
        }
        // A postfix operation must close at the end of this expression.
        if (value(end - 1) == ")") {
            for (auto i = begin + 1; i + 1 < end; ++i) {
                if (value(i) != "(" ||
                    matching_symbol(significant[i], "(", ")") != significant[end - 1])
                    continue;
                auto result = make(begin, end, ExpressionKind::call);
                result.arguments.push_back(parse(begin, i));
                auto start = i + 1;
                int depth = 0;
                for (auto j = start; j < end - 1; ++j) {
                    if (value(j) == "(" || value(j) == "[" || value(j) == "{") ++depth;
                    else if (value(j) == ")" || value(j) == "]" || value(j) == "}") --depth;
                    if (value(j) == "," && depth == 0) {
                        if (start < j) result.arguments.push_back(parse(start, j));
                        else error(j, "Call argument is missing", "GNR1015");
                        start = j + 1;
                    }
                }
                if (start < end - 1) result.arguments.push_back(parse(start, end - 1));
                else if (start > i + 1)
                    error(end - 2, "Call argument is missing", "GNR1015");
                return result;
            }
        }
        if (value(end - 1) == "]") {
            for (auto i = begin + 1; i + 1 < end; ++i) {
                if (value(i) != "[" ||
                    matching_symbol(significant[i], "[", "]") != significant[end - 1])
                    continue;
                auto result = make(begin, end, ExpressionKind::subscript);
                result.arguments.push_back(parse(begin, i));
                if (i + 1 < end - 1) result.arguments.push_back(parse(i + 1, end - 1));
                else error(i, "Subscript index is missing", "GNR1013");
                return result;
            }
        }
        if (end >= begin + 4 &&
            ((value(end - 3) == "-" && value(end - 2) == ">") ||
             (value(end - 3) == ":" && value(end - 2) == ":"))) {
            auto result = make(begin, end, ExpressionKind::member,
                               value(end - 3) + value(end - 2));
            result.arguments.push_back(parse(begin, end - 3));
            result.arguments.push_back(parse(end - 1, end));
            return result;
        }
        if (end >= begin + 3 && value(end - 2) == ".") {
            auto result = make(begin, end, ExpressionKind::member, value(end - 2));
            result.arguments.push_back(parse(begin, end - 2));
            result.arguments.push_back(parse(end - 1, end));
            return result;
        }
        return raw; // Native C++ interoperability remains source-preserving.
    };
    return parse(0, significant.size());
}


} // namespace gungnir::language
