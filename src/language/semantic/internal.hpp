#pragma once

// Internal to the semantic analyzer; split across the translation units in
// this directory. Not installed.

#include <gungnir/language/semantic.hpp>
#include <gungnir/language/type_system.hpp>

#include <string>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <string_view>
#include <vector>

namespace gungnir::language {

namespace semantic_internal {

[[nodiscard]] Type scalar_type(std::string_view name);

// Per-file analysis state: the project index and the diagnostics sink.
struct AnalysisContext {
    const SemanticIndex& index;
    std::vector<Diagnostic>& diagnostics;
    std::string source_name;

    [[nodiscard]] Type resolve_type(std::string_view name) const;
    void report(SourceSpan span, std::string message, std::string code);
};

void check_declared_type(AnalysisContext& context, std::string type_name, SourceSpan location);
[[nodiscard]] bool returns_on_all_paths(const std::vector<MethodStatement>& statements);
void check_method(AnalysisContext& context, const Program& program, const std::vector<std::size_t>& members, std::unordered_set<std::string>& global_values, const std::string& declaration_name, const FrameworkMethod* framework_method, const ControllerMethod* controller_method, const std::vector<MethodParameter>* parameters, const std::vector<MethodStatement>* body, SourceSpan span);
void check_member_declaration(AnalysisContext& context, const SemanticIndex* project, const Node& member, const FrameworkMethod* framework_method, const ControllerMethod* controller_method, std::string& name, SourceSpan& span);

// Type inference and statement checks for one method body. The references
// point at the enclosing declaration's analysis state.
struct MethodChecker {
    AnalysisContext& context;
    std::unordered_set<std::string>& global_values;
    const std::string& declaration_name;
    const std::string& return_type;
    std::unordered_map<std::string, Type>& local_types;
    std::unordered_set<std::string>& immutable_names;
    TypeSystem& type_system;
    const SemanticIndex& index = context.index;
    const std::unordered_map<std::string, FrameworkBaseKind>& types = context.index.types;

    Type infer(const Expression& expression);
    std::optional<Type> infer_list(const Expression& expression);
    std::optional<Type> infer_subscript(const Expression& expression);
    std::optional<Type> infer_call(const Expression& expression);
    std::optional<Type> infer_binary(const Expression& expression);
    void check_body(
        const std::vector<MethodStatement>& statements,
        std::unordered_map<std::string, Type>& scope, unsigned loop_depth,
        std::unordered_set<std::string> declared_here,
        std::unordered_set<std::string> constants
    );

    [[nodiscard]] Type resolve_type(std::string_view name) const {
        return context.resolve_type(name);
    }
    void report(SourceSpan span, std::string message, std::string code) {
        context.report(span, std::move(message), std::move(code));
    }
    void check_type(std::string type_name, SourceSpan location) {
        check_declared_type(context, std::move(type_name), location);
    }
};

} // namespace semantic_internal

using namespace semantic_internal;

} // namespace gungnir::language
