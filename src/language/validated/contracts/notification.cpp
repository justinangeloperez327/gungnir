#include "../internal.hpp"

namespace gungnir::language {

// Notification declarations: via() and channel contracts.
auto ValidationEngine::contracts_notification(std::size_t d) -> void {
    auto& declaration = v.syntax_.declarations[d];
    auto& resolved = v.declarations_[d];
    if (declaration.kind == DeclarationKind::notification) {
        const auto via_index = contract_method_index(d, "via");

        if (via_index == invalid_id) {
            report(
                declaration.origin,
                "Notification requires public synchronous via(Recipient recipient)",
                "GNR2306"
            );
        } else {
            const auto& via = declaration.methods[via_index];
            const auto& via_function =
                v.symbols_[resolved.methods[via_index].symbol];

            const bool recipient_valid =
                via_function.parameters.size() == 1 &&
                is_model_type(via_function.parameters[0]);

            const bool default_free =
                via.parameters.size() == 1 &&
                via.parameters[0].default_value == invalid_id;

            if (
                via.visibility != Visibility::public_ ||
                via.asynchronous ||
                !recipient_valid ||
                !default_free ||
                via_function.type !=
                    sequence("List", type_id("string"))
            ) {
                report(
                    via.origin,
                    "Notification via must be public, synchronous, accept one non-optional model recipient, and return List<string>",
                    "GNR2306"
                );
            }

            for (
                std::size_t m = 0;
                m < declaration.methods.size();
                ++m
            ) {
                const auto& method = declaration.methods[m];

                if (
                    method.name != "toMail" &&
                    method.name != "toDatabase"
                ) {
                    continue;
                }

                const auto& function =
                    v.symbols_[resolved.methods[m].symbol];

                if (
                    method.visibility != Visibility::public_ ||
                    method.asynchronous ||
                    function.parameters != via_function.parameters ||
                    method.parameters.size() != 1 ||
                    method.parameters[0].default_value != invalid_id
                ) {
                    report(
                        method.origin,
                        "Notification payload methods must use the same public synchronous recipient contract as via()",
                        "GNR2306"
                    );
                    continue;
                }

                if (method.name == "toMail") {
                    const auto owner = owner_of(function.type);

                    if (
                        owner == invalid_id ||
                        v.syntax_.declarations[
                            declaration_ids.at(owner)
                        ].kind != DeclarationKind::mail
                    ) {
                        report(
                            method.origin,
                            "Notification toMail must return a structured mail declaration",
                            "GNR2306"
                        );
                    }
                } else if (
                    type(function.type).name != "Json" &&
                    type(function.type).name != "Data"
                ) {
                    report(
                        method.origin,
                        "Notification toDatabase must return Json",
                        "GNR2306"
                    );
                }
            }
        }
    }
}

} // namespace gungnir::language
