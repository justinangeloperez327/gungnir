#include "internal.hpp"

namespace gungnir::language::semantic_internal {

// Fields, relations, injections and method names of one declaration member.
// Sets `name` and `span` for the duplicate checks that follow.
auto check_member_declaration(AnalysisContext& context, const SemanticIndex* project, const Node& member, const FrameworkMethod* framework_method, const ControllerMethod* controller_method, std::string& name, SourceSpan& span) -> void {
    const auto& types = context.index.types;
    const auto report = [&](SourceSpan location, std::string message, std::string code) { context.report(location, std::move(message), std::move(code)); };
            if (const auto* field = std::get_if<ModelField>(&member)) {
                name = field->name;
                span = field->declaration_span;
            } else if (const auto* relation =
                           std::get_if<ModelRelationship>(&member)) {
                name = relation->name;
                span = relation->span;
                const auto found = types.find(relation->related_type);
                if (found != types.end() && found->second != FrameworkBaseKind::model) {
                    report(span, "Relationship type '" + relation->related_type +
                                 "' is not a model", "GNR1303");
                } else if (project && project->closed_world &&
                           found == types.end()) {
                    report(span, "Unknown related model '" +
                                 relation->related_type + "'", "GNR1308");
                }
                if (!relation->through_type.empty()) {
                    const auto through = types.find(relation->through_type);
                    if (through != types.end() &&
                        through->second != FrameworkBaseKind::model) {
                        report(span, "Through relationship type '" +
                                     relation->through_type + "' is not a model",
                               "GNR1303");
                    } else if (project && project->closed_world &&
                               through == types.end()) {
                        report(span, "Unknown through model '" +
                                     relation->through_type + "'", "GNR1308");
                    }
                }
            } else if (const auto* injection =
                           std::get_if<InjectDeclaration>(&member)) {
                name = injection->name;
                span = injection->span;
            } else if (framework_method) {
                name = framework_method->name;
                span = framework_method->name_span;
            } else if (controller_method) {
                name = controller_method->name;
                span = controller_method->name_span;
            }
}

// Parameter and return types, the body and the return paths of one method.
auto check_method(AnalysisContext& context, const Program& program, const std::vector<std::size_t>& members, std::unordered_set<std::string>& global_values, const std::string& declaration_name, const FrameworkMethod* framework_method, const ControllerMethod* controller_method, const std::vector<MethodParameter>* parameters, const std::vector<MethodStatement>* body, SourceSpan span) -> void {
    const auto resolve_type = [&](std::string_view type_name) { return context.resolve_type(type_name); };
    const auto report = [&](SourceSpan location, std::string message, std::string code) { context.report(location, std::move(message), std::move(code)); };
            const auto check_type = [&](std::string type_name, SourceSpan location) {
                check_declared_type(context, std::move(type_name), location);
            };
            check_type(framework_method ? framework_method->return_type :
                       controller_method->return_type, span);
            std::unordered_set<std::string> parameter_names;
            for (const auto& parameter : *parameters) {
                check_type(parameter.type_name, parameter.span);
                if (!parameter_names.insert(parameter.name).second) {
                    report(parameter.span, "Duplicate parameter '" +
                         parameter.name + "'", "GNR1302");
                }
            }
            const auto& return_type = framework_method
                ? framework_method->return_type : controller_method->return_type;
            std::unordered_map<std::string, Type> local_types;
            for (const auto& parameter : *parameters) {
                local_types.insert_or_assign(
                    parameter.name, resolve_type(parameter.type_name)
                );
            }
            for (const auto value_index : members) {
                const auto& value = program.nodes[value_index];
                if (const auto* field = std::get_if<ModelField>(&value))
                    local_types.emplace(field->name, resolve_type(field->type_name));
                if (const auto* injection = std::get_if<InjectDeclaration>(&value))
                    local_types.emplace(injection->name, resolve_type(injection->type_name));
            }
            TypeSystem type_system;
            std::unordered_set<std::string> immutable_names;
            MethodChecker checker{
                context, global_values, declaration_name, return_type,
                local_types, immutable_names, type_system
            };
            auto method_scope = local_types;
            checker.check_body(*body, method_scope, 0, parameter_names, {});
            // A loop may never run; only an unconditional return or both
            // branches of a conditional guarantee a returned value.

            if (return_type != "void" &&
                !returns_on_all_paths(*body)) {
                report(span, "Non-void method may finish without returning a value",
                       "GNR1319");
            }
}

} // namespace gungnir::language::semantic_internal
