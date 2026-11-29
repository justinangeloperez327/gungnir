#include "internal.hpp"

namespace gungnir::language::transpiler_internal {

// Framework declarations must not nest inside other declarations.
auto check_declaration_nesting(const ParseResult& parsed, const std::vector<const Token*>& significant, const std::function<void(const Token&, std::string)>& unsupported) -> void {
    for (const auto& node : parsed.program.nodes) {
        const auto* declaration = std::get_if<FrameworkDeclaration>(&node);
        if (!declaration) continue;
        std::size_t nesting = 0;
        bool start = true;
        for (std::size_t i = 0; i < significant.size(); ++i) {
            const auto& token = *significant[i];
            if (token.offset < declaration->body_open_span.end ||
                token.offset >= declaration->body_end_span.begin) continue;
            if (nesting == 0 && i + 1 < significant.size()) {
                const auto& next = *significant[i + 1];
                if ((token.lexeme == "public" || token.lexeme == "private" ||
                     token.lexeme == "protected") && next.lexeme != ":")
                    unsupported(token, "Access modifiers require a colon in the current compiler");
                const bool relation = std::any_of(declaration->members.begin(),
                    declaration->members.end(), [&](std::size_t member) {
                        const auto* value = std::get_if<ModelRelationship>(&parsed.program.nodes[member]);
                        return value && token.offset >= value->span.begin && token.offset < value->span.end;
                    });
                if (start && token.word() && next.lexeme == "(" && !relation &&
                    token.lexeme != declaration->class_name)
                    unsupported(token, "Methods require an explicit return type in the current compiler");
                if (declaration->kind == FrameworkBaseKind::model && next.lexeme == "=" &&
                    (token.lexeme == "fillable" || token.lexeme == "hidden" ||
                     token.lexeme == "visible" || token.lexeme == "casts"))
                    unsupported(token, "This model metadata syntax is not implemented: " + token.lexeme);
                if (declaration->kind == FrameworkBaseKind::event &&
                    token.lexeme == "string" && i + 2 < significant.size() &&
                    significant[i + 2]->lexeme == ";")
                    unsupported(token, "Data-only event lowering is not implemented; use a native event class");
                if (!token.trivia()) start = false;
                if (token.lexeme == ";" || token.lexeme == ":") start = true;
            }
            if (token.lexeme == "{") ++nesting;
            if (token.lexeme == "}" && nesting) {
                --nesting;
                if (!nesting) start = true;
            }
        }
    }
}

} // namespace gungnir::language::transpiler_internal
