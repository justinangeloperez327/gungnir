#include "internal.hpp"

namespace gungnir::language {

Parser::Parser(std::vector<Token> tokens, std::string source_name)
    : tokens_(std::move(tokens)),
      source_name_(std::move(source_name)) {}

ParseResult Parser::parse() {
    scopes_.clear();
    scopes_.emplace_back();
    framework_names_.clear();
    result_ = {};
    std::optional<std::size_t> for_header_end;
    const auto binding_initializer = [&](std::size_t equals) -> Expression {
        if (scopes_.size() != 1) return {};
        const auto first = next_significant(equals);
        if (!first) return {};
        std::size_t depth = 0;
        for (auto cursor = *first; cursor < tokens_.size(); ++cursor) {
            if (tokens_[cursor].trivia()) continue;
            const auto& symbol = tokens_[cursor].lexeme;
            if (symbol == "(" || symbol == "[" || symbol == "{") ++depth;
            else if ((symbol == ")" || symbol == "]" || symbol == "}") &&
                     depth > 0) --depth;
            if (symbol == ";" && depth == 0) {
                const auto last = previous_significant(cursor);
                return last && *last >= *first
                    ? parse_expression(*first, *last) : Expression{};
            }
        }
        return {};
    };

    for (std::size_t index = 0; index < tokens_.size(); ++index) {
        const auto& token = tokens_[index];

        if (token.trivia() || token.kind == TokenKind::end) {
            continue;
        }
        if (token.lexeme == "for") {
            const auto open = next_significant(index);
            if (open && tokens_[*open].lexeme == "(") {
                const auto close = matching_symbol(*open, "(", ")");
                if (close) for_header_end = *close;
            }
        }

        if (token.kind == TokenKind::identifier && token.lexeme == "Application") {
            const auto previous = previous_significant(index);
            if (!previous || tokens_[*previous].lexeme != ":") {
                result_.program.nodes.push_back(ApplicationReference{
                    SourceSpan{token.offset, token.offset + token.lexeme.size(),
                               token.line, token.column}
                });
            }
        }

        if (token.lexeme == "{") {
            scopes_.emplace_back();
            continue;
        }

        if (token.lexeme == "}") {
            if (scopes_.size() > 1) {
                scopes_.pop_back();
            }
            continue;
        }

        parse_framework_declaration(index);
        parse_route_declaration(index);

        if (token.lexeme == "class") {
            const auto class_name = next_significant(index);
            if (!class_name || tokens_[*class_name].kind != TokenKind::identifier) {
                continue;
            }

            const auto colon = next_significant(*class_name);
            if (!colon || tokens_[*colon].lexeme != ":") {
                continue;
            }

            const auto base = next_significant(*colon);
            if (!base || !tokens_[*base].word()) {
                continue;
            }

            FrameworkBaseKind kind;
            bool framework_base = true;

            if (tokens_[*base].lexeme == "Model") {
                kind = FrameworkBaseKind::model;
            } else if (tokens_[*base].lexeme == "Controller") {
                kind = FrameworkBaseKind::controller;
            } else if (tokens_[*base].lexeme == "Migration") {
                kind = FrameworkBaseKind::migration;
            } else if (tokens_[*base].lexeme == "Middleware") {
                kind = FrameworkBaseKind::middleware;
            } else if (tokens_[*base].lexeme == "Policy") {
                kind = FrameworkBaseKind::policy;
            } else if (tokens_[*base].lexeme == "Event") {
                kind = FrameworkBaseKind::event;
            } else if (tokens_[*base].lexeme == "Listener") {
                kind = FrameworkBaseKind::listener;
            } else if (tokens_[*base].lexeme == "Notification") {
                kind = FrameworkBaseKind::notification;
            } else if (tokens_[*base].lexeme == "Mail") {
                kind = FrameworkBaseKind::mail;
            } else {
                framework_base = false;
            }

            if (framework_base) {
                const auto base_index = result_.program.nodes.size();
                result_.program.nodes.push_back(FrameworkBase{
                    token_span(tokens_[*base]),
                    tokens_[*class_name].lexeme,
                    kind
                });

                const auto body = next_significant(*base);
                if (body && tokens_[*body].lexeme == "{") {
                    const auto body_close =
                        matching_symbol(*body, "{", "}");

                    if (body_close) {
                        const auto members_begin = result_.program.nodes.size();
                        parse_framework_members(
                            tokens_[*class_name].lexeme,
                            kind,
                            *body,
                            *body_close
                        );
                        auto& declaration = std::get<FrameworkBase>(
                            result_.program.nodes[base_index]
                        );
                        declaration.declaration_span = SourceSpan{
                            token.offset,
                            tokens_[*body_close].offset +
                                tokens_[*body_close].lexeme.size(),
                            token.line, token.column
                        };
                        declaration.body_open_span = token_span(tokens_[*body]);
                        for (auto member = members_begin;
                             member < result_.program.nodes.size(); ++member) {
                            declaration.members.push_back(member);
                        }
                    }
                }
            }

            continue;
        }

        if (for_header_end && index <= *for_header_end) continue;

        if (token.lexeme == "const" && statement_start(index)) {
            const auto name = next_significant(index);
            if (name && tokens_[*name].kind == TokenKind::identifier) {
                const auto equals = next_significant(*name);

                if (equals && tokens_[*equals].lexeme == "=") {
                    const auto after_equals = next_significant(*equals);
                    const bool comparison =
                        after_equals && tokens_[*after_equals].lexeme == "=";

                    if (!comparison) {
                        const auto binding_name = tokens_[*name].lexeme;

                        if (declared_here(binding_name)) {
                            add_duplicate_diagnostic(tokens_[*name], binding_name);
                        } else {
                            declare(binding_name);
                        }

                        result_.program.nodes.push_back(InferredBinding{
                            SourceSpan{
                                token.offset,
                                tokens_[*name].offset,
                                token.line,
                                token.column
                            },
                            binding_name,
                            true,
                            binding_initializer(*equals)
                        });

                        continue;
                    }
                }
            }
        }

        register_explicit_declaration(index);

        if (
            token.kind == TokenKind::identifier &&
            statement_start(index)
        ) {
            const auto equals = next_significant(index);
            if (!equals || tokens_[*equals].lexeme != "=") {
                continue;
            }

            const auto after_equals = next_significant(*equals);
            if (after_equals && tokens_[*after_equals].lexeme == "=") {
                continue;
            }

            if (declared(token.lexeme)) {
                continue;
            }

            declare(token.lexeme);

            result_.program.nodes.push_back(InferredBinding{
                SourceSpan{
                    token.offset,
                    token.offset,
                    token.line,
                    token.column
                },
                token.lexeme,
                false,
                binding_initializer(*equals)
            });
        }
    }

    return result_;
}


} // namespace gungnir::language
