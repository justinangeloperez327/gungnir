#include "../internal.hpp"

namespace gungnir::language {

// Listener and job declarations: handle() signature.
auto ValidationEngine::contracts_handler(std::size_t d) -> void {
    auto& declaration = v.syntax_.declarations[d];
    auto& resolved = v.declarations_[d];
    if (
        declaration.kind == DeclarationKind::listener ||
        declaration.kind == DeclarationKind::job
    ) {
        const auto index = contract_method_index(d, "handle");

        if (index == invalid_id) {
            report(
                declaration.origin,
                declaration.kind == DeclarationKind::listener
                    ? "Listener requires handle(Event event)"
                    : "Job requires handle()",
                "GNR2303"
            );
        } else {
            const auto& method = declaration.methods[index];
            const auto& function =
                v.symbols_[resolved.methods[index].symbol];

            if (
                method.visibility != Visibility::public_ ||
                function.type != type_id("void")
            ) {
                report(
                    method.origin,
                    "Listener and job handle methods must be public and return void",
                    "GNR2303"
                );
            }

            if (declaration.kind == DeclarationKind::listener) {
                const bool one_event =
                    function.parameters.size() == 1 &&
                    !type(function.parameters[0]).optional;

                bool event_type = false;

                if (one_event) {
                    const auto owner =
                        owner_of(function.parameters[0]);

                    event_type =
                        owner != invalid_id &&
                        v.syntax_.declarations[
                            declaration_ids.at(owner)
                        ].kind == DeclarationKind::event;
                }

                if (
                    !one_event ||
                    !event_type ||
                    (!method.parameters.empty() &&
                     method.parameters[0].default_value != invalid_id)
                ) {
                    report(
                        method.origin,
                        "Listener handle requires one non-optional event parameter without a default value",
                        "GNR2303"
                    );
                }
            } else if (!method.parameters.empty()) {
                report(
                    method.origin,
                    "Job handle() does not accept parameters",
                    "GNR2303"
                );
            }
        }
    }
}

} // namespace gungnir::language
