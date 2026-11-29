#include "../internal.hpp"

namespace gungnir::language {

// Middleware declarations: handle() signature.
auto ValidationEngine::contracts_middleware(std::size_t d) -> void {
    auto& declaration = v.syntax_.declarations[d];
    auto& resolved = v.declarations_[d];
    if (declaration.kind == DeclarationKind::middleware) {
        const auto index = contract_method_index(d, "handle");

        if (index == invalid_id) {
            report(
                declaration.origin,
                "Middleware requires handle(Request request, Next next)",
                "GNR2301"
            );
        } else {
            const auto& method = declaration.methods[index];
            const auto& function =
                v.symbols_[resolved.methods[index].symbol];

            const bool parameters_valid =
                function.parameters.size() == 2 &&
                function.parameters[0] == type_id("Request") &&
                function.parameters[1] == type_id("Next");

            const bool defaults_valid =
                std::none_of(
                    method.parameters.begin(),
                    method.parameters.end(),
                    [](const auto& parameter) {
                        return parameter.default_value != invalid_id;
                    }
                );

            if (
                method.visibility != Visibility::public_ ||
                !parameters_valid ||
                !defaults_valid ||
                function.type != type_id("Response")
            ) {
                report(
                    method.origin,
                    "Middleware handle must be public and have the contract Response handle(Request, Next); async handle uses the same logical Response result",
                    "GNR2301"
                );
            }
        }
    }
}

} // namespace gungnir::language
