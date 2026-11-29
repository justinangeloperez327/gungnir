#include "internal.hpp"

namespace gungnir::language {

bool TranspileResult::success() const noexcept {
    return std::none_of(
        diagnostics.begin(),
        diagnostics.end(),
        [](const Diagnostic& diagnostic) {
            return diagnostic.level == DiagnosticLevel::error;
        }
    );
}

TranspileResult CompatibilityTranspiler::transpile(
    std::string_view source,
    std::string source_name,
    TranspileOptions options
) const {
    std::vector<Diagnostic> lexical_diagnostics;
    const auto tokens = Lexer{source}.tokenize(&lexical_diagnostics, source_name);
    if (!lexical_diagnostics.empty()) return {{}, std::move(lexical_diagnostics)};
    const auto unsupported = [&](const Token& token, std::string message) {
        lexical_diagnostics.push_back(Diagnostic{DiagnosticLevel::error,
            {source_name, token.line, token.column}, std::move(message), "GNR1330", {}});
    };
    std::vector<const Token*> significant;
    for (const auto& token : tokens)
        if (!token.trivia() && token.kind != TokenKind::end) significant.push_back(&token);
    std::size_t depth = 0;
    for (std::size_t i = 0; i < significant.size(); ++i) {
        const auto& token = *significant[i];
        if (depth == 0 && (token.lexeme == "module" || token.lexeme == "import" ||
                           token.lexeme == "function"))
            unsupported(token, "This declaration syntax is not implemented: " + token.lexeme);
        if (i + 1 < significant.size() && token.lexeme == "=" &&
            significant[i + 1]->lexeme == ">")
            unsupported(token, "Arrow callbacks are not implemented; use a native C++ lambda");
        if (token.lexeme == "{") ++depth;
        if (token.lexeme == "}" && depth) --depth;
    }
    if (!lexical_diagnostics.empty()) return {{}, std::move(lexical_diagnostics)};
    Parser parser{tokens, source_name};
    auto parsed = parser.parse();
    check_declaration_nesting(parsed, significant, unsupported);
    parsed.diagnostics.insert(parsed.diagnostics.end(), lexical_diagnostics.begin(),
                              lexical_diagnostics.end());
    auto semantic_diagnostics = SemanticAnalyzer{}.analyze(
        parsed.program, source_name, options.semantic_index
    );
    parsed.diagnostics.insert(parsed.diagnostics.end(),
        semantic_diagnostics.begin(), semantic_diagnostics.end());

    auto lowerings = run_lowerers(source, parsed, tokens, source_name);

    std::vector<SourceEdit> edits;
    edits.reserve(
        parsed.program.nodes.size() +
        lowerings.model.edits.size() +
        lowerings.controller.edits.size() +
        lowerings.async.edits.size() +
        lowerings.view.edits.size() +
        lowerings.middleware.edits.size() +
        lowerings.migration.edits.size() +
        lowerings.validation.edits.size()
    );

    append_framework_edits(parsed, edits);

    lower_list_literals(parsed, tokens, source_name, edits);

    declare_for_initializers(parsed, tokens, edits);

    append_lowering_edits(edits, lowerings);

    std::sort(
        edits.begin(),
        edits.end(),
        [](const SourceEdit& left, const SourceEdit& right) {
            if (left.begin != right.begin) {
                return left.begin < right.begin;
            }

            return left.end < right.end;
        }
    );

    std::string output;
    output.reserve(source.size() + edits.size() * 12);

    if (options.emit_line_directives) {
        output += "#line 1 \"" + escape_line_file(source_name) + "\"\n";
    }

    std::size_t cursor = 0;

    for (const auto& edit : edits) {
        if (
            edit.begin < cursor ||
            edit.end < edit.begin ||
            edit.end > source.size()
        ) {
            SourceLocation location{source_name, 1, 1};
            for (std::size_t i = 0; i < std::min(edit.begin, source.size()); ++i) {
                if (source[i] == '\n') {
                    ++location.line;
                    location.column = 1;
                } else {
                    ++location.column;
                }
            }
            parsed.diagnostics.push_back(Diagnostic{
                DiagnosticLevel::error,
                std::move(location),
                "Internal transpiler edit overlap", "GNR1901", {}
            });
            continue;
        }

        output.append(source.substr(cursor, edit.begin - cursor));
        output += edit.replacement;
        cursor = edit.end;
    }

    output.append(source.substr(cursor));

    if (std::any_of(parsed.diagnostics.begin(), parsed.diagnostics.end(),
                    [](const Diagnostic& d) { return d.level == DiagnosticLevel::error; }))
        output.clear();
    return TranspileResult{std::move(output), std::move(parsed.diagnostics)};
}

} // namespace gungnir::language

