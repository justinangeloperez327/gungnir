#include "../internal.hpp"

namespace gungnir::language {

// Relationship members and the model relation visitor.
auto CppIrLoweringRenderer::emit_class_relations(std::ostringstream& block, std::size_t id) -> void {
    const auto& declaration = s.declarations[id];
    const auto& resolution = p.declarations()[id];
    for (const auto& relation : resolution.relationships) {
        const auto& field = symbol(relation.field);
        block << type(field.type) << ' ' << field.cpp_name << '{';
        for (std::size_t k = 0; k < relation.keys.size(); ++k) {
            if (k) block << ',';
            block << quote(relation.keys[k]);
        }
        block << "};\n";
    }

    if (
        declaration.kind ==
        DeclarationKind::model
    ) {
        block
            << "template<class> friend struct "
               "gungnir::model::Generated;\n";
    }
}

} // namespace gungnir::language
