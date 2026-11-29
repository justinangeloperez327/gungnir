#include "../internal.hpp"

namespace gungnir::language {

// Event declarations: payload field contracts.
auto ValidationEngine::contracts_event(std::size_t d) -> void {
    auto& declaration = v.syntax_.declarations[d];
    if (declaration.kind == DeclarationKind::event) {
        if (
            !declaration.methods.empty() ||
            !declaration.metadata.empty() ||
            std::any_of(
                declaration.fields.begin(),
                declaration.fields.end(),
                [](const auto& field) {
                    return field.injection;
                }
            )
        ) {
            report(
                declaration.origin,
                "Events contain immutable data fields only",
                "GNR2305"
            );
        }
    }
}

} // namespace gungnir::language
