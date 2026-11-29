#include "internal.hpp"

namespace gungnir::language {

std::vector<MethodParameter> Parser::parse_parameters(
    std::size_t opening, std::size_t closing
) const {
    std::vector<MethodParameter> parameters;
    auto first = next_significant(opening);
    while (first && *first < closing) {
        auto last = *first;
        auto cursor = next_significant(last);
        std::size_t nested = 0;
        while (cursor && *cursor < closing) {
            const auto& value = tokens_[*cursor].lexeme;
            if (value == "<" || value == "(" || value == "[") {
                ++nested;
            } else if (value == ">" || value == ")" || value == "]") {
                if (nested > 0) --nested;
            }
            if (value == "," && nested == 0) break;
            last = *cursor;
            cursor = next_significant(last);
        }
        if (*first != last && tokens_[last].kind == TokenKind::identifier) {
            parameters.push_back(MethodParameter{
                SourceSpan{tokens_[*first].offset,
                           tokens_[last].offset + tokens_[last].lexeme.size(),
                           tokens_[*first].line, tokens_[*first].column},
                tokens_[*first].lexeme, tokens_[last].lexeme
            });
        }
        first = cursor ? next_significant(*cursor) : std::nullopt;
    }
    return parameters;
}

std::vector<MethodStatement> Parser::parse_method_body(
    std::size_t opening, std::size_t closing
) {
    std::vector<MethodStatement> statements;
    auto start = next_significant(opening);
    while (start && *start < closing) {
        auto cursor = *start;
        std::size_t braces = 0;
        std::size_t parentheses = 0;
        std::size_t brackets = 0;
        bool block = false;
        const auto& leading = tokens_[*start].lexeme;
        const bool block_statement = leading == "{" || leading == "if" ||
            leading == "while" || leading == "for" || leading == "switch" ||
            leading == "try" || leading == "catch";
        while (cursor < closing) {
            const auto& value = tokens_[cursor].lexeme;
            if (value == "(") ++parentheses;
            if (value == ")" && parentheses > 0) --parentheses;
            if (value == "[") ++brackets;
            if (value == "]" && brackets > 0) --brackets;
            if (value == "{") ++braces;
            if (value == "}" && braces > 0) {
                --braces;
                if (braces == 0 && parentheses == 0 && brackets == 0 &&
                    block_statement) {
                    block = true;
                    break;
                }
            }
            if (value == ";" && braces == 0 && parentheses == 0) break;
            const auto next = next_significant(cursor);
            if (!next || *next >= closing) break;
            cursor = *next;
        }
        if (block) {
            auto brace = *start;
            while (brace < cursor && tokens_[brace].lexeme != "{") {
                const auto next = next_significant(brace);
                if (!next) break;
                brace = *next;
            }
            const auto control = tokens_[*start].lexeme;
            const bool conditional = control == "if";
            const bool loop = control == "while" || control == "for";
            MethodStatement statement{
                SourceSpan{tokens_[*start].offset,
                           tokens_[cursor].offset + tokens_[cursor].lexeme.size(),
                           tokens_[*start].line, tokens_[*start].column},
                conditional ? StatementKind::conditional :
                    loop ? StatementKind::loop_ : StatementKind::block,
                parse_expression(*start, cursor)
            };
            statement.name = control;
            if (brace < cursor) {
                statement.children = parse_method_body(brace, cursor);
                const auto open = next_significant(*start);
                if ((conditional || loop) && open && tokens_[*open].lexeme == "(") {
                    const auto close = matching_symbol(*open, "(", ")");
                    const auto first = next_significant(*open);
                    const auto last = close ? previous_significant(*close) : std::nullopt;
                    if (close && first && last && *first < *close && *last >= *first) {
                        if (control == "for") {
                            auto part_start = *first;
                            std::size_t depth = 0;
                            for (auto at = *first; at <= *last; ++at) {
                                if (tokens_[at].trivia()) continue;
                                const auto& symbol = tokens_[at].lexeme;
                                if (symbol == "(" || symbol == "[" || symbol == "{") ++depth;
                                else if ((symbol == ")" || symbol == "]" ||
                                          symbol == "}") && depth > 0) --depth;
                                if (symbol != ";" || depth != 0) continue;
                                const auto end = previous_significant(at);
                                statement.for_parts.push_back(
                                    end && *end >= part_start &&
                                        tokens_[part_start].lexeme != ";"
                                        ? parse_expression(part_start, *end) : Expression{});
                                if (statement.for_parts.size() == 1 && end) {
                                    const bool immutable =
                                        tokens_[part_start].lexeme == "const";
                                    const auto name = immutable
                                        ? next_significant(part_start)
                                        : std::optional<std::size_t>{part_start};
                                    const auto equals = name
                                        ? next_significant(*name) : std::nullopt;
                                    const auto initializer = equals
                                        ? next_significant(*equals) : std::nullopt;
                                    if (name && equals && initializer &&
                                        tokens_[*name].kind == TokenKind::identifier &&
                                        tokens_[*equals].lexeme == "=" &&
                                        *initializer <= *end) {
                                        statement.for_binding_name = tokens_[*name].lexeme;
                                        statement.for_binding_immutable = immutable;
                                        statement.for_binding_initializer =
                                            parse_expression(*initializer, *end);
                                    }
                                }
                                const auto next = next_significant(at);
                                part_start = next ? *next : *close;
                            }
                            statement.for_parts.push_back(
                                part_start < *close
                                    ? parse_expression(part_start, *last) : Expression{});
                            if (statement.for_parts.size() == 3)
                                statement.expression = statement.for_parts[1];
                        } else {
                            statement.expression = parse_expression(*first, *last);
                        }
                    }
                }
            }
            if (conditional) {
                const auto otherwise = next_significant(cursor);
                if (otherwise && *otherwise < closing &&
                    tokens_[*otherwise].lexeme == "else") {
                    const auto branch = next_significant(*otherwise);
                    if (branch && tokens_[*branch].lexeme == "{") {
                        const auto end = matching_symbol(*branch, "{", "}");
                        if (end && *end < closing) {
                            statement.alternative = parse_method_body(*branch, *end);
                            cursor = *end;
                            statement.span.end = tokens_[cursor].offset +
                                                 tokens_[cursor].lexeme.size();
                        }
                    } else if (branch && tokens_[*branch].lexeme == "if") {
                        // Parse an else-if as a nested conditional without copying tokens.
                        auto nested = *branch;
                        while (nested < closing && tokens_[nested].lexeme != "{") {
                            const auto next = next_significant(nested);
                            if (!next) break;
                            nested = *next;
                        }
                        auto end = nested < closing
                            ? matching_symbol(nested, "{", "}") : std::nullopt;
                        if (end && *end < closing) {
                            // Include the rest of the else-if chain in this branch.
                            while (true) {
                                const auto following = next_significant(*end);
                                if (!following || *following >= closing ||
                                    tokens_[*following].lexeme != "else") break;
                                const auto arm = next_significant(*following);
                                if (!arm || *arm >= closing) break;
                                auto arm_open = *arm;
                                if (tokens_[arm_open].lexeme == "if") {
                                    while (arm_open < closing &&
                                           tokens_[arm_open].lexeme != "{") {
                                        const auto next = next_significant(arm_open);
                                        if (!next) break;
                                        arm_open = *next;
                                    }
                                }
                                if (arm_open >= closing ||
                                    tokens_[arm_open].lexeme != "{") break;
                                const auto arm_end = matching_symbol(arm_open, "{", "}");
                                if (!arm_end || *arm_end >= closing) break;
                                end = arm_end;
                            }
                            statement.alternative = parse_method_body(*otherwise, *end + 1);
                            cursor = *end;
                            statement.span.end = tokens_[cursor].offset +
                                                 tokens_[cursor].lexeme.size();
                        }
                    }
                }
            }
            statements.push_back(std::move(statement));
        } else if (tokens_[cursor].lexeme == ";") {
            const auto expression_start = next_significant(*start);
            const auto expression_end = previous_significant(cursor);
            const auto& keyword = tokens_[*start].lexeme;
            const auto kind = (keyword == "return" || keyword == "co_return")
                ? StatementKind::return_
                : keyword == "const" ? StatementKind::binding
                : keyword == "break" ? StatementKind::break_
                : keyword == "continue" ? StatementKind::continue_
                : StatementKind::expression;
            if ((kind == StatementKind::return_ || kind == StatementKind::break_ ||
                 kind == StatementKind::continue_) && expression_end &&
                *expression_end == *start) {
                statements.push_back(MethodStatement{
                    SourceSpan{tokens_[*start].offset, tokens_[cursor].offset + 1,
                               tokens_[*start].line, tokens_[*start].column},
                    kind, {}
                });
                start = next_significant(cursor);
                continue;
            }
            if (expression_start && expression_end &&
                *expression_start <= *expression_end) {
                auto value_start = kind == StatementKind::return_
                    ? *expression_start : *start;
                std::string binding_name;
                if (kind == StatementKind::binding) {
                    const auto equals = next_significant(*expression_start);
                    if (equals && tokens_[*equals].lexeme == "=") {
                        const auto initializer = next_significant(*equals);
                        if (initializer && *initializer < cursor) {
                            binding_name = tokens_[*expression_start].lexeme;
                            value_start = *initializer;
                        }
                    }
                }
                statements.push_back(MethodStatement{
                    SourceSpan{tokens_[*start].offset,
                               tokens_[cursor].offset + 1,
                               tokens_[*start].line, tokens_[*start].column},
                    kind,
                    parse_expression(value_start, *expression_end),
                    std::move(binding_name)
                });
                if (keyword == "throw") statements.back().name = "throw";
                auto type = std::optional<std::size_t>{*start};
                const bool immutable = tokens_[*type].lexeme == "const";
                if (immutable) type = next_significant(*type);
                auto local = type ? next_significant(*type) : std::nullopt;
                if (local && (tokens_[*local].lexeme == "&" ||
                              tokens_[*local].lexeme == "*"))
                    local = next_significant(*local);
                const auto marker = local ? next_significant(*local) : std::nullopt;
                if (kind != StatementKind::return_ && type && local && marker &&
                    tokens_[*type].word() && tokens_[*type].lexeme != "throw" &&
                    tokens_[*type].lexeme != "co_return" &&
                    tokens_[*local].kind == TokenKind::identifier &&
                    (tokens_[*marker].lexeme == "=" ||
                     tokens_[*marker].lexeme == ";")) {
                    auto& statement = statements.back();
                    statement.declared_name = tokens_[*local].lexeme;
                    statement.declared_type = tokens_[*type].lexeme;
                    statement.declared_immutable = immutable;
                    if (tokens_[*marker].lexeme == "=") {
                        const auto initializer = next_significant(*marker);
                        if (initializer && *initializer <= *expression_end)
                            statement.expression = parse_expression(*initializer, *expression_end);
                    } else statement.expression = {};
                }
            }
        }
        start = next_significant(cursor);
    }
    return statements;
}


} // namespace gungnir::language
