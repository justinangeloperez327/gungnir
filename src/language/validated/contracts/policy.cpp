#include "../internal.hpp"

namespace gungnir::language {

// Policy declarations: ability method signatures.
auto ValidationEngine::contracts_policy(std::size_t d) -> void {
    auto& declaration = v.syntax_.declarations[d];
    auto& resolved = v.declarations_[d];
    if (declaration.kind == DeclarationKind::policy) {
        std::size_t abilities = 0;

        for (
            std::size_t m = 0;
            m < declaration.methods.size();
            ++m
        ) {
            const auto& method = declaration.methods[m];

            if (method.visibility != Visibility::public_) {
                continue;
            }

            ++abilities;

            const auto& function =
                v.symbols_[resolved.methods[m].symbol];

            const bool defaults_valid =
                std::none_of(
                    method.parameters.begin(),
                    method.parameters.end(),
                    [](const auto& parameter) {
                        return parameter.default_value != invalid_id;
                    }
                );

            if (
                method.asynchronous ||
                function.parameters.size() != 2 ||
                !defaults_valid ||
                function.type != type_id("Decision") ||
                !is_model_type(
                    function.parameters.size() > 0
                        ? function.parameters[0]
                        : invalid_id
                ) ||
                !is_model_type(
                    function.parameters.size() > 1
                        ? function.parameters[1]
                        : invalid_id
                )
            ) {
                report(
                    method.origin,
                    "Public policy abilities must be synchronous Decision methods with exactly two non-optional model parameters: actor and resource",
                    "GNR2304"
                );
            }
        }

        if (abilities == 0) {
            report(
                declaration.origin,
                "Policy requires at least one public actor/resource ability",
                "GNR2304"
            );
        }
    }
}

} // namespace gungnir::language
