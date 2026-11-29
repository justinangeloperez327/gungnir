#include "../internal.hpp"

namespace gungnir::language {

// Listener handle() adapter and priority.
auto CppIrLoweringRenderer::emit_listener_members(std::ostringstream& block, std::size_t id) -> void {
    const auto& declaration = s.declarations[id];
    const auto& resolution = p.declarations()[id];
    if (
        declaration.kind ==
        DeclarationKind::listener
    ) {
        const auto it = std::find_if(
            declaration.methods.begin(),
            declaration.methods.end(),
            [](const auto& method) {
                return method.name == "handle";
            }
        );
        const auto index =
            static_cast<std::size_t>(
                it - declaration.methods.begin()
            );
        const auto event = type(
            symbol(
                resolution.methods[index].symbol
            ).parameters[0]
        );

        block
            << "static void register_listener("
               "gungnir::events::Dispatcher& "
               "dispatcher, std::shared_ptr<"
            << declaration.name
            << "> listener, int priority = "
            << (std::any_of(declaration.metadata.begin(),declaration.metadata.end(),[](const auto& value){return value.name == "priority";}) ? "" + declaration.name + "::priority" : "0")
            << ") { "
               "(void)dispatcher."
            << (
                it->asynchronous
                    ? "listen_async"
                    : "listen"
            )
            << "(std::string{"
            << event
            << "::event_name}, [listener]("
               "const gungnir::events::Event& "
               "event) "
            << (
                it->asynchronous
                    ? "-> gungnir::Task<void> "
                    : ""
            )
            << "{ "
            << (
                it->asynchronous
                    ? "co_await "
                    : ""
            )
            << "listener->handle(dynamic_cast<const "
            << event
            << "&>(event)); },priority); }\n";
    }
}

} // namespace gungnir::language
