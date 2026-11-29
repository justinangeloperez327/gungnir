#include "internal.hpp"

namespace gungnir::language::semantic_internal {

Type scalar_type(std::string_view name) {
    if (name == "string") return {TypeKind::string, "string", false};
    if (name == "bool" || name == "boolean") {
        return {TypeKind::boolean, "bool", false};
    }
    if (name == "int" || name == "integer" || name == "int64" ||
        name == "uint64") return {TypeKind::integer, "int", false};
    if (name == "float" || name == "double" || name == "decimal") {
        return {TypeKind::decimal, "decimal", false};
    }
    return {};
}

auto AnalysisContext::resolve_type(std::string_view name) const -> Type {
    auto type = scalar_type(name);
    if (!type.known() && index.types.contains(std::string{name}))
        type = {TypeKind::named, std::string{name}, false};
    return type;
}

auto AnalysisContext::report(SourceSpan span, std::string message, std::string code) -> void {
    diagnostics.push_back(Diagnostic{
        DiagnosticLevel::error,
        SourceLocation{source_name, span.line, span.column},
        std::move(message), std::move(code), {}
    });
}

// Reports a declared type that is neither a Gungnir type nor a known native
// or external type. Only applies to closed-world (whole project) analysis.
auto check_declared_type(AnalysisContext& context, std::string type_name, SourceSpan location) -> void {
    if (!context.index.closed_world) return;
    while (!type_name.empty() && (type_name.back() == '&' ||
           type_name.back() == '*' || type_name.back() == ' ')) type_name.pop_back();
    static const std::unordered_set<std::string> native_types{
        "void", "auto", "Response", "Request", "Next", "String", "Integer",
        "Boolean", "Int64", "UInt64", "Double", "Json", "Data", "Value",
        "Table", "std::string", "gungnir::Response", "gungnir::Request"
    };
    if (!context.resolve_type(type_name).known() &&
        !native_types.contains(type_name) && !context.index.external_types.contains(type_name))
        context.report(location, "Unknown type '" + type_name + "'", "GNR1326");
}

// A loop may never run; only an unconditional return or both branches of a
// conditional guarantee a returned value.
auto returns_on_all_paths(const std::vector<MethodStatement>& statements) -> bool {
    for (const auto& statement : statements) {
        if (statement.kind == StatementKind::return_ ||
            statement.name == "throw") return true;
        if (statement.kind == StatementKind::block &&
            returns_on_all_paths(statement.children)) return true;
        if (statement.kind == StatementKind::conditional &&
            !statement.alternative.empty() &&
            returns_on_all_paths(statement.children) &&
            returns_on_all_paths(statement.alternative)) return true;
    }
    return false;
}

} // namespace gungnir::language::semantic_internal
