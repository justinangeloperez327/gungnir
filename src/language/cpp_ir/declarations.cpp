#include "internal.hpp"

namespace gungnir::language {

auto CppIrLoweringRenderer::wrap_module(
    std::size_t module,
    std::string code
) const -> std::string {
    const auto name = ns(module);
    if (name.empty()) {
        return code;
    }

    return "namespace " + name + " {\n" +
        code + "}\n";
}

auto CppIrLoweringRenderer::origin_prefix(
    const Origin& value
) const -> std::string {
    if (!lines) {
        return {};
    }

    return "#line " + std::to_string(value.line) +
        " " + quote(value.file) + "\n";
}

auto CppIrLoweringRenderer::forward_declaration(
    std::size_t id
) -> CppIrDeclaration {
    const auto& declaration = s.declarations[id];
    std::ostringstream block;

    if (
        declaration.kind ==
        DeclarationKind::function
    ) {
        block
            << result(
                declaration.methods[0],
                p.declarations()[id].methods[0]
            )
            << ' '
            << declaration.name
            << '('
            << params(
                declaration.methods[0],
                p.declarations()[id].methods[0],
                true
            )
            << ");\n";

        return CppIrDeclaration{
            CppIrDeclarationKind::function_forward,
            s.modules[declaration.module].name,
            declaration.name,
            wrap_module(
                declaration.module,
                block.str()
            )
        };
    }

    block << "class " << declaration.name << ";\n";

    return CppIrDeclaration{
        CppIrDeclarationKind::class_forward,
        s.modules[declaration.module].name,
        declaration.name,
        wrap_module(
            declaration.module,
            block.str()
        )
    };
}

auto CppIrLoweringRenderer::model_metadata(
    std::size_t id
) -> CppIrDeclaration {
    const auto& declaration = s.declarations[id];
    const auto qualified = symbol(
        p.declarations()[id].symbol
    ).cpp_name;
    std::ostringstream block;

    block
        << "namespace gungnir::model { "
           "template<> struct Generated<"
        << qualified
        << "> { inline static constexpr auto "
           "attributes = std::tuple{";

    for (auto field_id :
         p.declarations()[id].fields) {
        block
            << "attribute("
            << quote(symbol(field_id).name)
            << ",&"
            << qualified
            << "::"
            << symbol(field_id).name
            << "),";
    }

    block << "}; inline static constexpr auto relations = std::tuple{";
    for (const auto& relation : p.declarations()[id].relationships) {
        const auto& field = symbol(relation.field);
        block << "relation(" << quote(field.name) << ",&" << qualified
              << "::" << field.cpp_name << "),";
    }
    block << "}; inline static constexpr auto accessors = std::tuple{";
    for (const auto& method : declaration.methods)
        if (appended(declaration, method.name))
            block << "accessor(" << quote(method.name) << ",&" << qualified << "::" << method.name << "),";
    block << "}; }; }\n";

    return CppIrDeclaration{
        CppIrDeclarationKind::model_metadata,
        s.modules[declaration.module].name,
        declaration.name,
        block.str()
    };
}

auto CppIrLoweringRenderer::declarations() -> std::vector<CppIrDeclaration> {
    std::vector<CppIrDeclaration> result;

    std::string preamble =
        "// Generated from a validated Gungnir program.\n"
        "#include <gungnir/language/runtime.hpp>\n"
        "#include <optional>\n"
        "#include <ranges>\n"
        "#include <tuple>\n"
        "static_assert("
        "gungnir::language::compiler_contract_version == \"";
    preamble += compiler_contract_version;
    preamble +=
        "\", \"Generated Gungnir source requires compiler/runtime "
        "contract ";
    preamble += compiler_contract_version;
    preamble += "\");\n";

    result.push_back(CppIrDeclaration{
        CppIrDeclarationKind::preamble,
        {},
        {},
        std::move(preamble)
    });

    for (
        std::size_t id = 0;
        id < s.declarations.size();
        ++id
    ) {
        result.push_back(
            forward_declaration(id)
        );
    }

    for (auto id : p.declaration_order()) {
        if (
            s.declarations[id].kind ==
            DeclarationKind::function
        ) {
            continue;
        }

        result.push_back(
            class_declaration(id)
        );
    }

    for (
        std::size_t id = 0;
        id < s.declarations.size();
        ++id
    ) {
        if (
            s.declarations[id].kind ==
            DeclarationKind::model
        ) {
            result.push_back(
                model_metadata(id)
            );
        }
    }

    return result;
}


} // namespace gungnir::language
