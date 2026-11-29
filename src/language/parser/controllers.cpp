#include "internal.hpp"

namespace gungnir::language {

void Parser::parse_controller_members(
    const std::string& class_name,
    std::size_t body_open,
    std::size_t body_close
) {
    std::unordered_set<std::string> injected_names;

    for (auto cursor = body_open + 1; cursor < body_close; ++cursor) {
        const auto& token = tokens_[cursor];

        if (token.trivia()) {
            continue;
        }

        if (token.lexeme == "inject") {
            const auto type = next_significant(cursor);
            const auto name =
                type ? next_significant(*type) : std::nullopt;
            const auto semicolon =
                name ? next_significant(*name) : std::nullopt;

            if (
                !type ||
                !name ||
                !semicolon ||
                *semicolon >= body_close ||
                !tokens_[*type].word() ||
                tokens_[*name].kind != TokenKind::identifier ||
                tokens_[*semicolon].lexeme != ";"
            ) {
                result_.diagnostics.push_back(Diagnostic{
                    DiagnosticLevel::error,
                    SourceLocation{source_name_, token.line, token.column},
                    "inject requires: inject Type name;",
                    "GNR1201",
                    "Declare an injected dependency with a type and field name."
                });
                continue;
            }

            if (!injected_names.insert(tokens_[*name].lexeme).second) {
                result_.diagnostics.push_back(Diagnostic{
                    DiagnosticLevel::error,
                    SourceLocation{
                        source_name_,
                        tokens_[*name].line,
                        tokens_[*name].column
                    },
                    "Duplicate injected dependency '" +
                        tokens_[*name].lexeme + "'",
                    "GNR1202",
                    "Use a unique name for each injected dependency."
                });
                cursor = *semicolon;
                continue;
            }

            result_.program.nodes.push_back(InjectDeclaration{
                SourceSpan{
                    token.offset,
                    tokens_[*name].offset + tokens_[*name].lexeme.size(),
                    token.line,
                    token.column
                },
                token_span(tokens_[*type]),
                token_span(tokens_[*name]),
                class_name,
                tokens_[*type].lexeme,
                tokens_[*name].lexeme
            });

            cursor = *semicolon;
            continue;
        }

        std::size_t return_type = cursor;
        bool asynchronous = false;

        if (token.lexeme == "async") {
            asynchronous = true;
            const auto next = next_significant(cursor);

            if (!next || *next >= body_close) {
                continue;
            }

            return_type = *next;
        }

        if (!tokens_[return_type].word()) {
            continue;
        }

        const auto name = next_significant(return_type);
        const auto open =
            name ? next_significant(*name) : std::nullopt;

        if (
            !name ||
            !open ||
            *open >= body_close ||
            tokens_[*name].kind != TokenKind::identifier ||
            tokens_[*open].lexeme != "("
        ) {
            continue;
        }

        const auto close = matching_symbol(*open, "(", ")");
        if (!close || *close >= body_close) {
            continue;
        }

        const auto method_open = next_significant(*close);
        if (
            !method_open ||
            *method_open >= body_close ||
            tokens_[*method_open].lexeme != "{"
        ) {
            continue;
        }

        const auto method_close =
            matching_symbol(*method_open, "{", "}");

        if (!method_close || *method_close > body_close) {
            continue;
        }

        result_.program.nodes.push_back(ControllerMethod{
            SourceSpan{
                token.offset,
                tokens_[*method_close].offset +
                    tokens_[*method_close].lexeme.size(),
                token.line,
                token.column
            },
            token_span(tokens_[return_type]),
            token_span(tokens_[*name]),
            class_name,
            tokens_[return_type].lexeme,
            tokens_[*name].lexeme,
            asynchronous,
            parse_parameters(*open, *close),
            parse_method_body(*method_open, *method_close)
        });

        cursor = *method_close;
    }
}


} // namespace gungnir::language
