#include "../internal.hpp"

namespace gungnir::language {

// Relationship declarations: hasOne, hasMany, belongsTo, ...
auto Parser::parse_model_relationship(const std::string& class_name, std::size_t body_close, std::size_t& cursor, std::unordered_set<std::string>& relationship_names) -> bool {
    const auto& token = tokens_[cursor];
    if (token.kind != TokenKind::identifier) {
        return false;
    }

    const auto method = relationship_method(cursor, body_close);
    if (!method) {
        return false;
    }
    // Optional-typed to match the token lookups below.
    const std::optional<std::size_t> factory = method->factory;
    const std::optional<std::size_t> method_close = method->method_close;
    const std::optional<ModelRelationshipKind> relationship = method->kind;

    const auto angle_open =
        next_significant(*factory);
    const auto related =
        angle_open
            ? next_significant(*angle_open)
            : std::nullopt;

    if (
        !angle_open ||
        !related ||
        *related >= *method_close ||
        tokens_[*angle_open].lexeme != "<" ||
        tokens_[*related].kind !=
            TokenKind::identifier
    ) {
        result_.diagnostics.push_back(Diagnostic{
            DiagnosticLevel::error,
            SourceLocation{
                source_name_,
                tokens_[*factory].line,
                tokens_[*factory].column
            },
            "Invalid model relationship declaration",
            "GNR1120",
            "Use syntax like 'posts() { return hasMany<Post>(); }'."
        });
        cursor = *method_close;
        return true;
    }

    std::string through_type;
    auto angle_close =
        next_significant(*related);

    if (
        angle_close &&
        *angle_close < *method_close &&
        tokens_[*angle_close].lexeme == ","
    ) {
        const auto through =
            next_significant(*angle_close);

        if (
            through &&
            *through < *method_close &&
            tokens_[*through].kind ==
                TokenKind::identifier
        ) {
            through_type =
                tokens_[*through].lexeme;
            angle_close =
                next_significant(*through);
        }
    }

    if (
        !angle_close ||
        *angle_close >= *method_close ||
        tokens_[*angle_close].lexeme != ">" ||
        (
            relationship_requires_through(
                *relationship
            ) &&
            through_type.empty()
        )
    ) {
        result_.diagnostics.push_back(Diagnostic{
            DiagnosticLevel::error,
            SourceLocation{
                source_name_,
                tokens_[*factory].line,
                tokens_[*factory].column
            },
            "Invalid relationship type arguments",
            "GNR1121",
            "Through relationships require both related and through model types."
        });
        cursor = *method_close;
        return true;
    }

    const auto args_open =
        next_significant(*angle_close);
    const auto args_close =
        args_open &&
        *args_open < *method_close &&
        tokens_[*args_open].lexeme == "("
            ? matching_symbol(
                *args_open,
                "(",
                ")"
            )
            : std::nullopt;
    const auto semicolon =
        args_close
            ? next_significant(*args_close)
            : std::nullopt;
    const auto after_return =
        semicolon
            ? next_significant(*semicolon)
            : std::nullopt;

    if (
        !args_open ||
        !args_close ||
        !semicolon ||
        !after_return ||
        *args_close >= *method_close ||
        *semicolon >= *method_close ||
        tokens_[*semicolon].lexeme != ";" ||
        *after_return != *method_close
    ) {
        result_.diagnostics.push_back(Diagnostic{
            DiagnosticLevel::error,
            SourceLocation{
                source_name_,
                tokens_[*factory].line,
                tokens_[*factory].column
            },
            "Relationship method must return one relationship expression",
            "GNR1122",
            "Keep the relationship body to a single return statement."
        });
        cursor = *method_close;
        return true;
    }

    std::vector<std::string> arguments;
    const bool valid_arguments =
        string_arguments(*args_open, *args_close, arguments);

    if (!valid_arguments) {
        result_.diagnostics.push_back(Diagnostic{
            DiagnosticLevel::error,
            SourceLocation{
                source_name_,
                tokens_[*args_open].line,
                tokens_[*args_open].column
            },
            "Relationship key overrides must be string literals",
            "GNR1123",
            "Use quoted column or pivot names in relationship arguments."
        });
        cursor = *method_close;
        return true;
    }

    if (
        !relationship_names.insert(
            token.lexeme
        ).second
    ) {
        result_.diagnostics.push_back(Diagnostic{
            DiagnosticLevel::error,
            SourceLocation{
                source_name_,
                token.line,
                token.column
            },
            "Duplicate model relationship '" +
                token.lexeme + "'",
            "GNR1124",
            "Declare each model relationship only once."
        });
        cursor = *method_close;
        return true;
    }

    result_.program.nodes.push_back(
        ModelRelationship{
            SourceSpan{
                token.offset,
                tokens_[*method_close].offset +
                    tokens_[*method_close].lexeme.size(),
                token.line,
                token.column
            },
            class_name,
            token.lexeme,
            *relationship,
            tokens_[*related].lexeme,
            through_type,
            std::move(arguments)
        }
    );

    cursor = *method_close;
    return true;

    return false;
}

// Matches `name() { return kind<Related...>(...); }` and returns the
// relationship factory token, the method's closing brace and the kind.
auto Parser::relationship_method(std::size_t cursor, std::size_t body_close) const
    -> std::optional<RelationshipMethod> {
    const auto open_paren = next_significant(cursor);

    if (!(open_paren && *open_paren < body_close && tokens_[*open_paren].lexeme == "(")) {
        return std::nullopt;
    }

    const auto close_paren =
        matching_symbol(*open_paren, "(", ")");
    const auto first_parameter =
        next_significant(*open_paren);

    if (!(close_paren && first_parameter && *close_paren < body_close && *first_parameter == *close_paren)) {
        return std::nullopt;
    }

    const auto method_open =
        next_significant(*close_paren);

    if (!(method_open && *method_open < body_close && tokens_[*method_open].lexeme == "{")) {
        return std::nullopt;
    }

    const auto method_close =
        matching_symbol(*method_open, "{", "}");

    if (!(method_close && *method_close <= body_close)) {
        return std::nullopt;
    }

    const auto returned =
        next_significant(*method_open);
    const auto factory =
        returned &&
        *returned < *method_close &&
        tokens_[*returned].lexeme == "return"
            ? next_significant(*returned)
            : std::nullopt;
    const auto relationship =
        factory && *factory < *method_close
            ? model_relationship_kind(
                tokens_[*factory].lexeme
            )
            : std::nullopt;

    if (!(relationship)) {
        return std::nullopt;
    }

    return RelationshipMethod{*factory, *method_close, *relationship};
}

// Collects the string literals between `open` and `close`, separated by
// commas. Returns false when an argument is not a string literal.
auto Parser::string_arguments(
    std::size_t open,
    std::size_t close,
    std::vector<std::string>& arguments
) const -> bool {
    for (
        auto argument = open + 1;
        argument < close;
        ++argument
    ) {
        if (tokens_[argument].trivia()) {
            continue;
        }

        if (tokens_[argument].lexeme == ",") {
            continue;
        }

        if (
            tokens_[argument].kind !=
            TokenKind::string_literal
        ) {
            return false;
        }

        arguments.push_back(
            unquote(tokens_[argument].lexeme)
        );
    }

    return true;
}

} // namespace gungnir::language
