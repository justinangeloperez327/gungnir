#include "../internal.hpp"

namespace gungnir::language {

// Class head: origin, name and framework base class.
auto CppIrLoweringRenderer::emit_class_head(std::ostringstream& block, std::size_t id) -> void {
    const auto& declaration = s.declarations[id];
    block << origin_prefix(declaration.origin)
          << "class " << declaration.name;

    switch (declaration.kind) {
    case DeclarationKind::model:
        block << " : public gungnir::Model<"
              << declaration.name << '>';
        break;
    case DeclarationKind::middleware:
        block << " : public gungnir::Middleware";
        break;
    case DeclarationKind::controller:
        block << " : public gungnir::Controller";
        break;
    case DeclarationKind::migration:
        block << " : public gungnir::Migration";
        break;
    case DeclarationKind::event:
        block << " : public gungnir::events::Event";
        break;
    case DeclarationKind::job:
        block << " : public gungnir::queue::Job";
        break;
    default:
        break;
    }

    block << " {\npublic:\n";
}

} // namespace gungnir::language
