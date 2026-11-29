#include "../internal.hpp"

namespace gungnir::language {

// Mail message adapter.
auto CppIrLoweringRenderer::emit_mail_members(std::ostringstream& block, std::size_t id) -> void {
    const auto& declaration = s.declarations[id];
    if (
        declaration.kind ==
        DeclarationKind::mail
    ) {
        block
            << "gungnir::mail::Message message() { "
               "gungnir::mail::Message value; "
               "value.subject(subject());";

        for (const auto& method :
             declaration.methods) {
            if (
                method.name == "text" ||
                method.name == "html"
            ) {
                block
                    << "value."
                    << method.name
                    << '('
                    << method.name
                    << "());";
            }

            if (method.name == "content") {
                block
                    << "value.html(std::string{"
                       "content().body()});";
            }
        }

        block << "return value; }\n";
    }
}

} // namespace gungnir::language
