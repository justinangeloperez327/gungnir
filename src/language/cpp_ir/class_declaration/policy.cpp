#include "../internal.hpp"

namespace gungnir::language {

// Policy ability dispatch.
auto CppIrLoweringRenderer::emit_policy_members(std::ostringstream& block, std::size_t id) -> void {
    const auto& declaration = s.declarations[id];
    const auto& resolution = p.declarations()[id];
    if (
        declaration.kind ==
        DeclarationKind::policy
    ) {
        block
            << "static void register_policy("
               "gungnir::auth::ResourceAuthorization& "
               "authorization, std::shared_ptr<"
            << declaration.name
            << "> policy) {\n";

        std::vector<TypeId> actor_types;
        for (const auto& method : resolution.methods) {
            const auto& function = symbol(method.symbol);
            if (function.parameters.size() != 2) continue;
            const auto actor = function.parameters.front();
            if (std::find(actor_types.begin(), actor_types.end(), actor) != actor_types.end()) continue;
            for (std::size_t d = 0; d < s.declarations.size(); ++d) {
                if (s.declarations[d].kind == DeclarationKind::model && symbol(p.declarations()[d].symbol).type == actor) {
                    block << "authorization.model_actor<" << type(actor) << ">();\n";
                    actor_types.push_back(actor); break;
                }
            }
        }

        for (
            std::size_t method_id = 0;
            method_id <
                declaration.methods.size();
            ++method_id
        ) {
            const auto& method =
                declaration.methods[method_id];
            const auto& function = symbol(
                resolution.methods[method_id].symbol
            );

            if (
                function.parameters.size() == 2 &&
                !method.asynchronous &&
                method.visibility ==
                    Visibility::public_
            ) {
                block
                    << "authorization.define<"
                    << type(function.parameters[0])
                    << ','
                    << type(function.parameters[1])
                    << ">("
                    << quote(method.name)
                    << ",[policy](const "
                    << type(function.parameters[0])
                    << "& actor,const "
                    << type(function.parameters[1])
                    << "& resource) { return "
                       "policy->"
                    << method.name
                    << "(actor,resource); });\n";
            }
        }

        block << "}\n";
    }
}

} // namespace gungnir::language
