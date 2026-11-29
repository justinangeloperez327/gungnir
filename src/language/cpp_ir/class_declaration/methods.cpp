#include "../internal.hpp"

namespace gungnir::language {

// Event/job identity and user-declared methods.
auto CppIrLoweringRenderer::emit_class_methods(std::ostringstream& block, std::size_t id) -> void {
    const auto& declaration = s.declarations[id];
    const auto& resolution = p.declarations()[id];
    const auto module = s.declarations[id].module;
    if (
        declaration.kind ==
            DeclarationKind::event ||
        declaration.kind ==
            DeclarationKind::job
    ) {
        block
            << "inline static constexpr "
               "std::string_view event_name = "
            << quote(
                s.modules[module].name.empty()
                    ? declaration.name
                    : s.modules[module].name +
                        "." + declaration.name
            )
            << ";\nstd::string_view name() "
               "const noexcept override { "
               "return event_name; }\n";
    }

    for (
        std::size_t method_id = 0;
        method_id < declaration.methods.size();
        ++method_id
    ) {
        const auto& method =
            declaration.methods[method_id];

        block
            << (
                method.visibility ==
                        Visibility::private_
                    ? "private:\n"
                    : method.visibility ==
                            Visibility::protected_
                        ? "protected:\n"
                        : "public:\n"
            )
            << result(
                method,
                resolution.methods[method_id]
            )
            << ' '
            << method.name
            << '('
            << params(
                method,
                resolution.methods[method_id],
                true
            )
            << ')'
            << (
                declaration.kind ==
                        DeclarationKind::migration &&
                (
                    method.name == "up" ||
                    method.name == "down"
                )
                    ? " override"
                    : ""
            )
            << (declaration.kind == DeclarationKind::model && appended(declaration, method.name) ? " const" : "")
            << ";\n";
    }
}

} // namespace gungnir::language
