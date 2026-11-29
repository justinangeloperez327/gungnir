#include "../internal.hpp"

namespace gungnir::language {

// Migration declarations: up()/down() signatures.
auto ValidationEngine::contracts_migration(std::size_t d) -> void {
    auto& declaration = v.syntax_.declarations[d];
    auto& resolved = v.declarations_[d];
    if (declaration.kind == DeclarationKind::migration) {
        for (const auto& name : {"up", "down"}) {
            const auto index = contract_method_index(d, name);

            if (index == invalid_id) {
                report(
                    declaration.origin,
                    "Migration requires public synchronous void up() and down() methods",
                    "GNR2302"
                );
                continue;
            }

            const auto& method = declaration.methods[index];
            const auto& function =
                v.symbols_[resolved.methods[index].symbol];

            if (
                method.visibility != Visibility::public_ ||
                method.asynchronous ||
                !method.parameters.empty() ||
                function.type != type_id("void")
            ) {
                report(
                    method.origin,
                    "Migration requires public synchronous void up() and down() methods",
                    "GNR2302"
                );
            }
        }
    }
}

} // namespace gungnir::language
