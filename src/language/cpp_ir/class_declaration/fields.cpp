#include "../internal.hpp"

namespace gungnir::language {

// Field members with accessors, readonly guards and model attribute bindings.
auto CppIrLoweringRenderer::emit_class_fields(std::ostringstream& block, std::size_t id) -> void {
    const auto& declaration = s.declarations[id];
    const auto& resolution = p.declarations()[id];
    std::string primary{"id"};
    for (const auto& metadata : declaration.metadata) {
        if (metadata.name == "primaryKey") {
            primary =
                s.expressions[metadata.value].text;
        }
    }

    for (auto field_id : resolution.fields) {
        const auto& field = symbol(field_id);
        const bool readonly =
            field.immutable &&
            field.kind !=
                ResolvedSymbolKind::injection;

        block
            << (
                field.visibility == Visibility::private_
                    ? "private:\n"
                    : field.visibility ==
                            Visibility::protected_
                        ? "protected:\n"
                        : "public:\n"
            )
            << (readonly ? "const " : "");

        if (
            declaration.kind ==
            DeclarationKind::model
        ) {
            block
                << (
                    field.name == primary
                        ? "gungnir::PrimaryKey<"
                        : "gungnir::Field<"
                )
                << type(field.type)
                << '>';
        } else if (
            field.kind ==
            ResolvedSymbolKind::injection
        ) {
            block
                << "std::shared_ptr<"
                << type(field.type)
                << '>';
        } else {
            block << type(field.type);
        }

        block << ' ' << field.name;

        const auto original = std::find_if(
            declaration.fields.begin(),
            declaration.fields.end(),
            [&](const auto& value) {
                return value.name == field.name;
            }
        );

        if (
            original != declaration.fields.end() &&
            original->initializer != invalid_id
        ) {
            const auto initial = convert(expr(original->initializer),field.type,p.expressions()[original->initializer].type);
            if (declaration.kind == DeclarationKind::model && field.name == primary) {
                bool incrementing = p.types()[field.type].name != "string";
                for (const auto& metadata : declaration.metadata)
                    if (metadata.name == "incrementing") incrementing = s.expressions[metadata.value].text == "true";
                block << " = gungnir::PrimaryKey<" << type(field.type) << ">::with_value(" << quote(primary) << ',' << (incrementing ? "true" : "false") << ',' << initial << ')';
            } else block << " = " << initial;
        } else if (
            declaration.kind ==
                DeclarationKind::model &&
            field.name == primary
        ) {
            bool incrementing = true;
            for (const auto& metadata :
                 declaration.metadata) {
                if (
                    metadata.name ==
                    "incrementing"
                ) {
                    incrementing =
                        s.expressions[
                            metadata.value
                        ].text == "true";
                }
            }

            block
                << '{'
                << quote(primary)
                << ','
                << (
                    incrementing &&
                    p.types()[field.type].name !=
                        "string"
                        ? "true"
                        : "false"
                )
                << '}';
        } else {
            block << "{}";
        }

        block << ";\n";
    }
}

} // namespace gungnir::language
