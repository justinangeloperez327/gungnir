#include "../internal.hpp"

namespace gungnir::language {

// Mail declarations: subject, view and payload contracts.
auto ValidationEngine::contracts_mail(std::size_t d) -> void {
    auto& declaration = v.syntax_.declarations[d];
    auto& resolved = v.declarations_[d];
    if (declaration.kind == DeclarationKind::mail) {
        const auto subject_index = contract_method_index(d, "subject");

        if (subject_index == invalid_id) {
            report(
                declaration.origin,
                "Mail requires subject()",
                "GNR2307"
            );
        }

        bool has_html = false;
        bool has_content = false;

        for (
            std::size_t m = 0;
            m < declaration.methods.size();
            ++m
        ) {
            const auto& method = declaration.methods[m];

            if (
                method.name != "subject" &&
                method.name != "text" &&
                method.name != "html" &&
                method.name != "content"
            ) {
                continue;
            }

            const auto& function =
                v.symbols_[resolved.methods[m].symbol];

            if (
                method.asynchronous ||
                !method.parameters.empty()
            ) {
                report(
                    method.origin,
                    "Mail composition methods must be synchronous and parameterless",
                    "GNR2307"
                );
            }

            if (
                (method.name == "subject" ||
                 method.name == "text" ||
                 method.name == "html") &&
                function.type != type_id("string")
            ) {
                report(
                    method.origin,
                    "Mail subject/text/html methods must return string",
                    "GNR2307"
                );
            }

            if (
                method.name == "content" &&
                function.type != type_id("Response")
            ) {
                report(
                    method.origin,
                    "Mail content() must return Response",
                    "GNR2307"
                );
            }

            has_html |= method.name == "html";
            has_content |= method.name == "content";
        }

        if (has_html && has_content) {
            report(
                declaration.origin,
                "Mail cannot declare both html() and content(); choose one HTML body source",
                "GNR2307"
            );
        }
    }
}

} // namespace gungnir::language
