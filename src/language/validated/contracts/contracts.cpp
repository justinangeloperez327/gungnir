#include "../internal.hpp"

namespace gungnir::language {

// Index of the method called `name` on declaration `d`, or invalid_id.
auto ValidationEngine::contract_method_index(std::size_t d, std::string_view name) -> std::size_t {
    const auto& declaration = v.syntax_.declarations[d];
    const auto found = std::find_if(
        declaration.methods.begin(),
        declaration.methods.end(),
        [&](const auto& method) {
            return method.name == name;
        }
    );

    return found == declaration.methods.end()
        ? invalid_id
        : static_cast<std::size_t>(
            found - declaration.methods.begin()
        );
}

// True when `id` names a non-optional model type.
auto ValidationEngine::is_model_type(TypeId id) -> bool {
    if (id == invalid_id || type(id).optional) {
        return false;
    }

    const auto owner = owner_of(id);

    return
        owner != invalid_id &&
        v.syntax_.declarations[
            declaration_ids.at(owner)
        ].kind == DeclarationKind::model;
}

// Checks the framework contract of declaration `d`. Each declaration kind
// has its own file in this directory; metadata and model checks run for
// every declaration and return early when they do not apply.
auto ValidationEngine::contracts(std::size_t d) -> void {
    contracts_event(d);

    contracts_middleware(d);

    contracts_migration(d);

    contracts_handler(d);

    contracts_policy(d);

    contracts_notification(d);

    contracts_mail(d);

    contracts_metadata(d);

    contracts_model(d);
}

} // namespace gungnir::language
