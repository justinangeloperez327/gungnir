#include "internal.hpp"

namespace gungnir::language {

std::optional<std::size_t> Parser::next_significant(
    std::size_t index
) const {
    for (auto cursor = index + 1; cursor < tokens_.size(); ++cursor) {
        if (!tokens_[cursor].trivia() && tokens_[cursor].kind != TokenKind::end) {
            return cursor;
        }
    }

    return std::nullopt;
}

std::optional<std::size_t> Parser::previous_significant(
    std::size_t index
) const {
    if (index == 0) {
        return std::nullopt;
    }

    auto cursor = index;
    while (cursor > 0) {
        --cursor;
        if (!tokens_[cursor].trivia() && tokens_[cursor].kind != TokenKind::end) {
            return cursor;
        }
    }

    return std::nullopt;
}

std::optional<std::size_t> Parser::matching_symbol(
    std::size_t opening,
    std::string_view open,
    std::string_view close
) const {
    std::size_t depth = 0;

    for (auto index = opening; index < tokens_.size(); ++index) {
        if (tokens_[index].trivia()) {
            continue;
        }

        if (tokens_[index].lexeme == open) {
            ++depth;
            continue;
        }

        if (tokens_[index].lexeme == close) {
            if (depth == 0) {
                return std::nullopt;
            }

            --depth;
            if (depth == 0) {
                return index;
            }
        }
    }

    return std::nullopt;
}

bool Parser::statement_start(std::size_t index) const {
    const auto previous = previous_significant(index);
    if (!previous) {
        return true;
    }

    const auto& lexeme = tokens_[*previous].lexeme;
    return lexeme == "{" || lexeme == "}" || lexeme == ";";
}

bool Parser::declared(const std::string& name) const {
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
        if (scope->contains(name)) {
            return true;
        }
    }

    return false;
}

bool Parser::declared_here(const std::string& name) const {
    return !scopes_.empty() && scopes_.back().contains(name);
}

void Parser::declare(std::string name) {
    if (scopes_.empty()) {
        scopes_.emplace_back();
    }

    scopes_.back().insert(std::move(name));
}

void Parser::add_duplicate_diagnostic(
    const Token& token,
    const std::string& name
) {
    result_.diagnostics.push_back(Diagnostic{
        DiagnosticLevel::error,
        SourceLocation{source_name_, token.line, token.column},
        "Binding '" + name + "' is already declared in this scope"
    });
}


} // namespace gungnir::language
