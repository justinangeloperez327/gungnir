#include "internal.hpp"

namespace gungnir::language {

CppIrProject CppIrLowerer::lower(
    const ValidatedProject& project,
    bool line_directives
) const {
    CppIrProject result;

    result.interface_declarations =
        CppIrLoweringRenderer{
            project,
            line_directives
        }.declarations();

    result.header_declarations =
        CppIrLoweringRenderer{
            project,
            false
        }.declarations();

    CppIrLoweringRenderer{
        project,
        line_directives
    }.lower_structural_functions(result);

    for (const auto& module : project.syntax().modules) {
        if (module.routes.empty()) continue;
        auto scope = module.name; std::string ns;
        for (char c : scope) ns += c == '.' ? "::" : std::string{c};
        const auto declaration = std::string{"void gnr_register_routes(gungnir::Application& app);\n"};
        const auto spelling = scope.empty() ? declaration : "namespace gnr::" + ns + " {\n" + declaration + "}\n";
        const CppIrDeclaration forward{CppIrDeclarationKind::function_forward,module.name,"gnr_register_routes",spelling};
        result.interface_declarations.push_back(forward); result.header_declarations.push_back(forward);
    }

    return result;
}

std::string dump_cpp_ir(const CppIrProject& project) {
    std::ostringstream out;

    out << "cpp-ir structural\n";
    for (std::size_t i = 0; i < project.routes.size(); ++i) {
        const auto& route = project.routes[i];
        out << "route " << i << ' ' << static_cast<int>(route.method) << ' ' << route.path << ' ' << route.name << ' ' << route.controller.spelling << "::" << route.action << '\n';
        for (const auto& parameter : route.parameters) out << "  binding " << static_cast<int>(parameter.binding) << ' ' << parameter.name << ' ' << parameter.type.spelling << '\n';
        for (const auto& middleware : route.middleware) out << "  middleware " << middleware.type.spelling << ' ' << middleware.alias << '\n';
        for (const auto& constraint : route.constraints) out << "  constraint " << constraint.parameter << ' ' << constraint.expression << '\n';
    }

    for (std::size_t i = 0; i < project.interface_declarations.size(); ++i) {
        const auto& declaration = project.interface_declarations[i];
        out << "declaration " << i
            << ' ' << static_cast<int>(declaration.kind);
        if (!declaration.module.empty()) {
            out << " module=" << declaration.module;
        }
        if (!declaration.name.empty()) {
            out << " name=" << declaration.name;
        }
        out << '\n';
    }

    for (std::size_t i = 0; i < project.functions.size(); ++i) {
        const auto& function = project.functions[i];
        out << "function " << i << ' ';
        if (!function.module.empty()) {
            out << function.module << "::";
        }
        if (!function.owner.empty()) {
            out << function.owner << "::";
        }
        out << function.name << " -> "
            << function.result.spelling
            << (function.coroutine ? " coroutine" : "")
            << '\n';

        for (auto statement : function.body) {
            out << "  statement " << statement
                << ' ' << static_cast<int>(
                    project.statements.at(statement).kind
                )
                << '\n';
        }
    }

    for (std::size_t i = 0; i < project.expressions.size(); ++i) {
        const auto& expression = project.expressions[i];
        out << "expression " << i
            << ' ' << static_cast<int>(expression.kind)
            << " : " << expression.type.spelling
            << '\n';
    }

    for (const auto& unit : project.units) {
        out << "unit " << unit.module
            << " functions";
        for (auto function : unit.functions) {
            out << ' ' << function;
        }
        out << '\n';
    }

    return out.str();
}

}
