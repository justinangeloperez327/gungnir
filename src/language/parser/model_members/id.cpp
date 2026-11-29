#include "../internal.hpp"

namespace gungnir::language {

// The `id` primary key shorthand.
auto Parser::parse_model_id(const std::string& class_name, std::size_t body_close, std::size_t& cursor, std::unordered_set<std::string>& field_names) -> bool {
const auto& token = tokens_[cursor];
    if (token.lexeme == "id") {
        const auto semicolon = next_significant(cursor);

        if (
            semicolon &&
            *semicolon < body_close &&
            tokens_[*semicolon].lexeme == ";"
        ) {
            if (!field_names.insert("id").second) {
                result_.diagnostics.push_back(Diagnostic{
                    DiagnosticLevel::error,
                    SourceLocation{source_name_, token.line, token.column},
                    "Duplicate model field 'id'",
                    "GNR1110",
                    "Declare each model field only once."
                });
            } else {
                result_.program.nodes.push_back(ModelField{
                    SourceSpan{
                        token.offset,
                        tokens_[*semicolon].offset +
                            tokens_[*semicolon].lexeme.size(),
                        token.line,
                        token.column
                    },
                    token_span(token),
                    class_name,
                    "integer",
                    "id",
                    false,
                    true,
                    true
                });
            }

            cursor = *semicolon;
            return true;
        }
    }
return false;
}

} // namespace gungnir::language
