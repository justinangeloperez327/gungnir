#include "internal.hpp"

namespace gungnir::language::transpiler_internal {

// Edits that turn framework declarations into native C++ classes.
auto append_framework_edits(const ParseResult& parsed, std::vector<SourceEdit>& edits) -> void {
    for (const auto& node : parsed.program.nodes) {
        std::visit(
            [&](const auto& value) {
                using NodeType = std::decay_t<decltype(value)>;

                if constexpr (std::same_as<NodeType, InferredBinding>) {
                    edits.push_back(SourceEdit{
                        value.span.begin,
                        value.span.end,
                        value.immutable ? "const auto " : "auto "
                    });
                } else if constexpr (std::same_as<NodeType, ApplicationReference>) {
                    edits.push_back(SourceEdit{
                        value.span.begin, value.span.end, "gungnir::Application"
                    });
                } else if constexpr (std::same_as<NodeType, FrameworkDeclaration>) {
                    edits.push_back(SourceEdit{
                        value.keyword_span.begin, value.keyword_span.end, "class"
                    });
                    edits.push_back(SourceEdit{
                        value.name_end_span.begin, value.name_end_span.end,
                        " : " + framework_base(value.kind, value.class_name)
                    });
                    if (value.needs_semicolon &&
                        value.kind != FrameworkBaseKind::model &&
                        value.kind != FrameworkBaseKind::controller &&
                        value.kind != FrameworkBaseKind::migration &&
                        value.kind != FrameworkBaseKind::middleware) {
                        edits.push_back(SourceEdit{
                            value.body_end_span.begin, value.body_end_span.end, ";"
                        });
                    }
                    if (value.kind != FrameworkBaseKind::model &&
                        value.kind != FrameworkBaseKind::controller &&
                        value.kind != FrameworkBaseKind::migration &&
                        value.kind != FrameworkBaseKind::middleware) {
                        edits.push_back(SourceEdit{
                            value.body_open_span.end, value.body_open_span.end,
                            "\npublic:\n"
                        });
                    }
                } else if constexpr (std::same_as<NodeType, FrameworkBase>) {
                    edits.push_back(SourceEdit{
                        value.span.begin,
                        value.span.end,
                        framework_base(value.kind, value.class_name)
                    });
                    if (value.kind != FrameworkBaseKind::model &&
                        value.kind != FrameworkBaseKind::controller &&
                        value.kind != FrameworkBaseKind::migration &&
                        value.kind != FrameworkBaseKind::middleware &&
                        value.declaration_span.end > value.span.end) {
                        edits.push_back(SourceEdit{
                            value.body_open_span.end, value.body_open_span.end,
                            "\npublic:\n"
                        });
                    }
                }
            },
            node
        );
    }
}

} // namespace gungnir::language::transpiler_internal
