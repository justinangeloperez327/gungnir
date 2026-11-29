#include "internal.hpp"

namespace gungnir::language {

void Parser::parse_framework_methods(
    const std::string& class_name,
    FrameworkBaseKind kind,
    std::size_t body_open,
    std::size_t body_close
) {
    for (auto cursor = body_open + 1; cursor < body_close; ++cursor) {
        const auto& token = tokens_[cursor];
        if (token.trivia()) {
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
        const auto open = name ? next_significant(*name) : std::nullopt;

        if (
            !name || !open || *open >= body_close ||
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
            !method_open || *method_open >= body_close ||
            tokens_[*method_open].lexeme != "{"
        ) {
            continue;
        }

        const auto method_close = matching_symbol(*method_open, "{", "}");
        if (!method_close || *method_close > body_close) {
            continue;
        }

        result_.program.nodes.push_back(FrameworkMethod{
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
            kind,
            tokens_[return_type].lexeme,
            tokens_[*name].lexeme,
            asynchronous,
            parse_parameters(*open, *close),
            parse_method_body(*method_open, *method_close)
        });

        cursor = *method_close;
    }
}

void Parser::parse_framework_members(
    const std::string& class_name,
    FrameworkBaseKind kind,
    std::size_t body_open,
    std::size_t body_close
) {
    if (kind == FrameworkBaseKind::model) {
        parse_model_members(class_name, body_open, body_close);
        return;
    }

    if (kind == FrameworkBaseKind::controller) {
        parse_controller_members(class_name, body_open, body_close);
        return;
    }

    parse_framework_methods(
        class_name,
        kind,
        body_open,
        body_close
    );
}

void Parser::parse_framework_declaration(std::size_t index) {
    const auto kind = framework_kind(tokens_[index].lexeme);
    if (!kind || !statement_start(index) || scopes_.size() != 1) {
        return;
    }

    const auto name = next_significant(index);
    if (!name || tokens_[*name].kind != TokenKind::identifier) {
        result_.diagnostics.push_back(Diagnostic{
            DiagnosticLevel::error,
            SourceLocation{
                source_name_,
                tokens_[index].line,
                tokens_[index].column
            },
            declaration_name(*kind) + " declaration requires a name",
            "GNR1001",
            "Use syntax like '" + tokens_[index].lexeme + " User { }'."
        });
        return;
    }

    const auto body = next_significant(*name);
    if (!body || tokens_[*body].lexeme != "{") {
        result_.diagnostics.push_back(Diagnostic{
            DiagnosticLevel::error,
            SourceLocation{
                source_name_,
                tokens_[*name].line,
                tokens_[*name].column
            },
            declaration_name(*kind) + " declaration requires a body",
            "GNR1002",
            "Add a '{ ... }' body after the declaration name."
        });
        return;
    }

    const auto body_close = matching_symbol(*body, "{", "}");
    if (!body_close) {
        result_.diagnostics.push_back(Diagnostic{
            DiagnosticLevel::error,
            SourceLocation{
                source_name_,
                tokens_[*body].line,
                tokens_[*body].column
            },
            declaration_name(*kind) + " body is missing a closing brace",
            "GNR1003",
            "Close the declaration body with '}'."
        });
        return;
    }

    if (!framework_names_.insert(tokens_[*name].lexeme).second) {
        result_.diagnostics.push_back(Diagnostic{
            DiagnosticLevel::error,
            SourceLocation{source_name_, tokens_[*name].line,
                           tokens_[*name].column},
            "Duplicate framework declaration '" + tokens_[*name].lexeme + "'",
            "GNR1004",
            "Give each framework declaration a unique name."
        });
    }

    const auto after_body = next_significant(*body_close);
    const bool has_semicolon =
        after_body && tokens_[*after_body].lexeme == ";";

    const auto declaration_index = result_.program.nodes.size();
    result_.program.nodes.push_back(FrameworkDeclaration{
        token_span(tokens_[index]),
        SourceSpan{
            tokens_[*name].offset + tokens_[*name].lexeme.size(),
            tokens_[*name].offset + tokens_[*name].lexeme.size(),
            tokens_[*name].line,
            tokens_[*name].column + tokens_[*name].lexeme.size()
        },
        SourceSpan{
            tokens_[*body_close].offset +
                tokens_[*body_close].lexeme.size(),
            tokens_[*body_close].offset +
                tokens_[*body_close].lexeme.size(),
            tokens_[*body_close].line,
            tokens_[*body_close].column +
                tokens_[*body_close].lexeme.size()
        },
        tokens_[*name].lexeme,
        *kind,
        !has_semicolon,
        SourceSpan{tokens_[index].offset,
                   tokens_[*body_close].offset + tokens_[*body_close].lexeme.size(),
                   tokens_[index].line, tokens_[index].column},
        {},
        token_span(tokens_[*body])
    });

    const auto members_begin = result_.program.nodes.size();
    parse_framework_members(
        tokens_[*name].lexeme,
        *kind,
        *body,
        *body_close
    );
    auto& declaration = std::get<FrameworkDeclaration>(
        result_.program.nodes[declaration_index]
    );
    for (auto member = members_begin; member < result_.program.nodes.size(); ++member) {
        declaration.members.push_back(member);
    }
}

void Parser::register_explicit_declaration(std::size_t index) {
    if (!statement_start(index)) {
        return;
    }

    const auto& first = tokens_[index];

    if (first.lexeme == "const") {
        const auto type = next_significant(index);
        if (!type || tokens_[*type].kind != TokenKind::identifier) {
            return;
        }

        const auto name = next_significant(*type);
        if (!name || tokens_[*name].kind != TokenKind::identifier) {
            return;
        }

        const auto after = next_significant(*name);
        if (!after) {
            return;
        }

        const auto& marker = tokens_[*after].lexeme;
        if (marker == "=" || marker == ";" || marker == "{") {
            declare(tokens_[*name].lexeme);
        }

        return;
    }

    if (first.kind != TokenKind::identifier) {
        return;
    }

    const auto name = next_significant(index);
    if (!name || tokens_[*name].kind != TokenKind::identifier) {
        return;
    }

    const auto after = next_significant(*name);
    if (!after) {
        return;
    }

    const auto& marker = tokens_[*after].lexeme;
    if (marker == "=" || marker == ";" || marker == "{") {
        declare(tokens_[*name].lexeme);
    }
}


} // namespace gungnir::language
