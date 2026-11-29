#include "../internal.hpp"

namespace gungnir::language {

// Data constructors for non-model declarations and jobs.
auto CppIrLoweringRenderer::emit_class_constructors(std::ostringstream& block, std::size_t id) -> void {
    const auto& declaration = s.declarations[id];
    const auto& resolution = p.declarations()[id];
    if (
        declaration.kind !=
            DeclarationKind::model &&
        !resolution.fields.empty()
    ) {
        block << declaration.name << '(';
        bool comma = false;

        for (auto field_id : resolution.fields) {
            const auto& field = symbol(field_id);

            if (comma) {
                block << ',';
            }
            comma = true;

            if (
                field.kind ==
                ResolvedSymbolKind::injection
            ) {
                block
                    << "std::shared_ptr<"
                    << type(field.type)
                    << ">";
            } else {
                block << type(field.type);
            }

            block << " gnr_" << field.name;
        }

        block << ") : ";
        comma = false;

        for (auto field_id : resolution.fields) {
            const auto& field = symbol(field_id);

            if (comma) {
                block << ',';
            }
            comma = true;

            block
                << field.name
                << "(std::move(gnr_"
                << field.name
                << "))";
        }

        block << " {}\n";
    }

    if (declaration.kind == DeclarationKind::job && std::any_of(resolution.fields.begin(),resolution.fields.end(),[&](auto field_id){return symbol(field_id).kind == ResolvedSymbolKind::injection;})) {
        block << declaration.name << '('; bool comma = false;
        for (auto field_id : resolution.fields) if (symbol(field_id).kind != ResolvedSymbolKind::injection) {
            if (comma) block << ',';
            comma = true; block << type(symbol(field_id).type) << " gnr_" << symbol(field_id).name;
        }
        block << ") : " << declaration.name << '('; comma = false;
        for (auto field_id : resolution.fields) {
            if (comma) block << ',';
            comma = true;
            if (symbol(field_id).kind == ResolvedSymbolKind::injection) block << "nullptr";
            else block << "std::move(gnr_" << symbol(field_id).name << ')';
        }
        block << ") {}\n";
    }
}

} // namespace gungnir::language
