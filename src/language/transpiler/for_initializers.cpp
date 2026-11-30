#include "internal.hpp"

namespace gungnir::language::transpiler_internal {

// Declares inferred for-loop bindings in `statements`. `visible` holds the
// names already declared in the enclosing scopes. (A named recursive
// function rather than a self-passing generic lambda: Clang 18 crashes on
// the lambda form.)
auto declare_for_initializers_in(
    const std::vector<Token>& tokens,
    std::vector<SourceEdit>& edits,
    const std::vector<MethodStatement>& statements,
    std::unordered_set<std::string> visible
) -> void {
    for (const auto& statement : statements) {
        auto nested = visible;
        if (statement.kind == StatementKind::loop_ && statement.name == "for" &&
            !statement.for_parts.empty() &&
            !statement.for_binding_name.empty()) {
            const auto& initializer = statement.for_parts.front();
            if (statement.for_binding_immutable) {
                edits.push_back(SourceEdit{initializer.span.begin,
                                           initializer.span.begin + 5,
                                           "const auto"});
            } else if (!visible.contains(statement.for_binding_name)) {
                edits.push_back(SourceEdit{initializer.span.begin,
                                           initializer.span.begin, "auto "});
            }
            nested.insert(statement.for_binding_name);
        }
        declare_for_initializers_in(tokens, edits, statement.children, nested);
        declare_for_initializers_in(tokens, edits, statement.alternative, visible);
        if (statement.kind == StatementKind::binding && !statement.name.empty())
            visible.insert(statement.name);
        if (statement.kind == StatementKind::expression &&
            statement.expression.kind == ExpressionKind::binary &&
            statement.expression.text == "=" &&
            !statement.expression.arguments.empty() &&
            statement.expression.arguments.front().kind == ExpressionKind::name)
            visible.insert(statement.expression.arguments.front().text);
        // Native C++ typed locals remain source-preserving, but their names
        // must be visible to later inferred for-loop initializers.
        if (statement.kind == StatementKind::expression) {
            std::array<const Token*, 3> words{};
            std::size_t count = 0;
            auto token = std::lower_bound(tokens.begin(), tokens.end(),
                statement.span.begin, [](const Token& candidate, std::size_t offset) {
                    return candidate.offset < offset;
                });
            for (; token != tokens.end() && token->offset < statement.span.end &&
                   count < words.size(); ++token) {
                if (!token->trivia()) words[count++] = &*token;
            }
            if (count == 3 && words[0]->word() &&
                words[1]->kind == TokenKind::identifier &&
                (words[2]->lexeme == "=" || words[2]->lexeme == ";"))
                visible.insert(words[1]->lexeme);
        }
    }
}

// Edits that declare inferred for-loop bindings (auto / const auto).
auto declare_for_initializers(const ParseResult& parsed, const std::vector<Token>& tokens, std::vector<SourceEdit>& edits) -> void {
    for (const auto& node : parsed.program.nodes) {
        const auto* framework = std::get_if<FrameworkMethod>(&node);
        const auto* controller = std::get_if<ControllerMethod>(&node);
        if (!framework && !controller) continue;
        std::unordered_set<std::string> visible;
        const auto& parameters = framework ? framework->parameters : controller->parameters;
        for (const auto& parameter : parameters) visible.insert(parameter.name);
        declare_for_initializers_in(tokens, edits,
                               framework ? framework->body : controller->body,
                               std::move(visible));
    }
}

} // namespace gungnir::language::transpiler_internal
