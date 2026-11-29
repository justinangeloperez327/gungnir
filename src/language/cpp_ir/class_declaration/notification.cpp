#include "../internal.hpp"

namespace gungnir::language {

// Notification channel adapters.
auto CppIrLoweringRenderer::emit_notification_members(std::ostringstream& block, std::size_t id) -> void {
    const auto& declaration = s.declarations[id];
    const auto& resolution = p.declarations()[id];
    const auto module = s.declarations[id].module;
    if (
        declaration.kind ==
        DeclarationKind::notification
    ) {
        const auto it = std::find_if(
            declaration.methods.begin(),
            declaration.methods.end(),
            [](const auto& method) {
                return method.name == "via";
            }
        );
        const auto index =
            static_cast<std::size_t>(
                it - declaration.methods.begin()
            );
        const auto& function = symbol(
            resolution.methods[index].symbol
        );

        block
            << "inline static constexpr "
               "std::string_view "
               "notification_name = "
            << quote(
                s.modules[module].name.empty()
                    ? declaration.name
                    : s.modules[module].name +
                        "." + declaration.name
            )
            << ";\n";

        if (function.parameters.size() == 1) {
            block
                << "auto bind("
                << type(function.parameters[0])
                << " recipient) const { return "
                   "gungnir::language::runtime::"
                   "BoundNotification<"
                << declaration.name
                << ','
                << type(function.parameters[0])
                << ">{*this,std::move(recipient)}; }\n";
        }
    }
}

} // namespace gungnir::language
