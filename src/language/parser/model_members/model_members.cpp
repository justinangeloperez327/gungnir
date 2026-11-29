#include "../internal.hpp"

namespace gungnir::language {

void Parser::parse_model_members(
    const std::string& class_name,
    std::size_t body_open,
    std::size_t body_close
) {
    std::unordered_set<std::string> field_names;
    std::unordered_set<std::string> relationship_names;

    for (auto cursor = body_open + 1; cursor < body_close; ++cursor) {
        const auto& token = tokens_[cursor];

        if (token.trivia()) {
            continue;
        }

        const auto configuration =
            model_configuration_kind(token.lexeme);

        if (parse_model_configuration(class_name, body_close, cursor, configuration)) continue;

        if (parse_model_id(class_name, body_close, cursor, field_names)) continue;

        if (parse_model_relationship(class_name, body_close, cursor, relationship_names)) continue;

        if (!scalar_type(token.lexeme)) {
            continue;
        }

        auto name = next_significant(cursor);
        bool nullable = false;

        if (name && tokens_[*name].lexeme == "?") {
            nullable = true;
            name = next_significant(*name);
        }

        if (
            !name ||
            *name >= body_close ||
            tokens_[*name].kind != TokenKind::identifier
        ) {
            continue;
        }

        const auto marker = next_significant(*name);
        if (
            !marker ||
            *marker >= body_close ||
            (
                tokens_[*marker].lexeme != ";" &&
                tokens_[*marker].lexeme != "="
            )
        ) {
            continue;
        }

        const auto field_name = tokens_[*name].lexeme;

        if (!field_names.insert(field_name).second) {
            result_.diagnostics.push_back(Diagnostic{
                DiagnosticLevel::error,
                SourceLocation{
                    source_name_,
                    tokens_[*name].line,
                    tokens_[*name].column
                },
                "Duplicate model field '" + field_name + "'",
                "GNR1110",
                "Declare each model field only once."
            });
            continue;
        }

        result_.program.nodes.push_back(ModelField{
            SourceSpan{
                token.offset,
                tokens_[*name].offset + tokens_[*name].lexeme.size(),
                token.line,
                token.column
            },
            SourceSpan{
                token.offset,
                tokens_[*name].offset,
                token.line,
                token.column
            },
            class_name,
            token.lexeme,
            field_name,
            nullable,
            field_name == "id",
            false
        });

        cursor = *name;
    }
}


} // namespace gungnir::language
