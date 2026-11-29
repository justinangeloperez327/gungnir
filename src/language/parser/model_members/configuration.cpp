#include "../internal.hpp"

namespace gungnir::language {

// Model configuration statements: table, connection, timestamps, ...
auto Parser::parse_model_configuration(const std::string& class_name, std::size_t body_close, std::size_t& cursor, const std::optional<ModelConfigurationKind>& configuration) -> bool {
const auto& token = tokens_[cursor];
    if (configuration) {
        const auto equals = next_significant(cursor);
        const auto value =
            equals ? next_significant(*equals) : std::nullopt;
        const auto semicolon =
            value ? next_significant(*value) : std::nullopt;

        if (
            !equals ||
            !value ||
            !semicolon ||
            *semicolon >= body_close ||
            tokens_[*equals].lexeme != "=" ||
            tokens_[*semicolon].lexeme != ";"
        ) {
            result_.diagnostics.push_back(Diagnostic{
                DiagnosticLevel::error,
                SourceLocation{source_name_, token.line, token.column},
                "Invalid model configuration '" + token.lexeme + "'",
                "GNR1101",
                "Use '" + token.lexeme + " = value;'."
            });
            return true;
        }

        const bool string_configuration =
            *configuration == ModelConfigurationKind::table ||
            *configuration == ModelConfigurationKind::connection;

        if (
            string_configuration &&
            tokens_[*value].kind != TokenKind::string_literal
        ) {
            result_.diagnostics.push_back(Diagnostic{
                DiagnosticLevel::error,
                SourceLocation{
                    source_name_,
                    tokens_[*value].line,
                    tokens_[*value].column
                },
                token.lexeme + " must be a string",
                "GNR1102",
                "Use a quoted string value."
            });
            cursor = *semicolon;
            return true;
        }

        const bool enabled = tokens_[*value].lexeme == "true";
        const bool disabled = tokens_[*value].lexeme == "false";

        if (!string_configuration && !enabled && !disabled) {
            result_.diagnostics.push_back(Diagnostic{
                DiagnosticLevel::error,
                SourceLocation{
                    source_name_,
                    tokens_[*value].line,
                    tokens_[*value].column
                },
                token.lexeme + " must be true or false",
                "GNR1103",
                "Use a boolean literal."
            });
            cursor = *semicolon;
            return true;
        }

        result_.program.nodes.push_back(ModelConfiguration{
            SourceSpan{
                token.offset,
                tokens_[*semicolon].offset +
                    tokens_[*semicolon].lexeme.size(),
                token.line,
                token.column
            },
            class_name,
            *configuration,
            string_configuration
                ? unquote(tokens_[*value].lexeme)
                : tokens_[*value].lexeme,
            enabled
        });

        cursor = *semicolon;
        return true;
    }
return false;
}

} // namespace gungnir::language
