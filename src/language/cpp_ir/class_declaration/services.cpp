#include "../internal.hpp"

namespace gungnir::language {

// Injected-service constructors and model default attributes.
auto CppIrLoweringRenderer::emit_class_services(std::ostringstream& block, std::size_t id) -> void {
    const auto& declaration = s.declarations[id];
    const auto& resolution = p.declarations()[id];
    if (
        std::any_of(
            resolution.fields.begin(),
            resolution.fields.end(),
            [&](auto field_id) {
                return symbol(field_id).kind ==
                    ResolvedSymbolKind::injection;
            }
        )
    ) {
        block
            << "template<class Resolver> requires (std::same_as<Resolver,gungnir::Container> || std::same_as<Resolver,gungnir::ServiceScope>) static std::shared_ptr<"
            << declaration.name
            << "> make(Resolver& container";

        for (auto field_id : resolution.fields) {
            const auto& field = symbol(field_id);
            if (
                field.kind !=
                ResolvedSymbolKind::injection
            ) {
                block
                    << ','
                    << type(field.type)
                    << " gnr_"
                    << field.name;
            }
        }

        block
            << ") { return std::make_shared<"
            << declaration.name
            << ">(";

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
                    << "container.template resolve<"
                    << type(field.type)
                    << ">()";
            } else {
                block
                    << "std::move(gnr_"
                    << field.name
                    << ')';
            }
        }

        block << "); }\n";
    }

    if (
        declaration.kind ==
            DeclarationKind::model &&
        std::none_of(
            declaration.metadata.begin(),
            declaration.metadata.end(),
            [](const auto& metadata) {
                return metadata.name == "table";
            }
        )
    ) {
        const auto table = detail::model_table_name(declaration.name);

        block
            << "inline static constexpr "
               "gungnir::Table table{"
            << quote(table)
            << "};\n";
    }
}

} // namespace gungnir::language
