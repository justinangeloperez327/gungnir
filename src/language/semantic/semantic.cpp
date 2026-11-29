#include "internal.hpp"

namespace gungnir::language {

void SemanticIndex::add(const Program& program, std::string_view source_name) {
    for (const auto& node : program.nodes) {
        const auto* base = std::get_if<FrameworkBase>(&node);
        const auto* framework = std::get_if<FrameworkDeclaration>(&node);
        if (!base && !framework) continue;
        const auto& name = base ? base->class_name : framework->class_name;
        const auto kind = base ? base->kind : framework->kind;
        const auto& members = base ? base->members : framework->members;
        types.emplace(name, kind);
        declaration_sources[name].insert(std::string{source_name});
        for (const auto member_index : members) {
            const auto& member = program.nodes[member_index];
            if (const auto* method = std::get_if<ControllerMethod>(&member)) {
                actions[name].insert(method->name);
                MethodSignature signature;
                signature.return_type = method->return_type;
                for (const auto& parameter : method->parameters)
                    signature.parameters.push_back(parameter.type_name);
                methods[name + "::" + method->name].push_back(std::move(signature));
            } else if (const auto* framework_method = std::get_if<FrameworkMethod>(&member)) {
                MethodSignature signature;
                signature.return_type = framework_method->return_type;
                for (const auto& parameter : framework_method->parameters)
                    signature.parameters.push_back(parameter.type_name);
                methods[name + "::" + framework_method->name].push_back(std::move(signature));
            }
        }
    }
}

std::vector<Diagnostic> SemanticAnalyzer::analyze(
    const Program& program, std::string_view source_name,
    const SemanticIndex* project
) const {
    std::vector<Diagnostic> diagnostics;
    bool already_indexed = project != nullptr;
    if (project) {
        for (const auto& node : program.nodes) {
            const auto* base = std::get_if<FrameworkBase>(&node);
            const auto* framework = std::get_if<FrameworkDeclaration>(&node);
            if (!base && !framework) continue;
            const auto& name = base ? base->class_name : framework->class_name;
            const auto found = project->declaration_sources.find(name);
            if (found == project->declaration_sources.end() ||
                !found->second.contains(std::string{source_name})) {
                already_indexed = false;
                break;
            }
        }
    }
    SemanticIndex local_index;
    if (!already_indexed) {
        if (project) local_index = *project;
        local_index.add(program, source_name);
    }
    const auto& index = already_indexed ? *project : local_index;
    const auto& types = index.types;
    const auto& actions = index.actions;
    AnalysisContext context{index, diagnostics, std::string{source_name}};
    const auto report = [&](SourceSpan span, std::string message, std::string code) {
        context.report(span, std::move(message), std::move(code));
    };

    std::unordered_set<std::string> global_values = index.external_values;
    for (const auto& node : program.nodes)
        if (const auto* binding = std::get_if<InferredBinding>(&node)) {
            bool member = false;
            for (const auto& owner : program.nodes) {
                if (const auto* declaration = std::get_if<FrameworkDeclaration>(&owner))
                    member |= binding->span.begin >= declaration->span.begin &&
                              binding->span.end <= declaration->span.end;
                if (const auto* declaration = std::get_if<FrameworkBase>(&owner))
                    member |= binding->span.begin >= declaration->declaration_span.begin &&
                              binding->span.end <= declaration->declaration_span.end;
            }
            if (!member) global_values.insert(binding->name);
        }
    std::unordered_set<std::string> declarations_in_file;
    for (const auto& node : program.nodes) {
        const auto* base = std::get_if<FrameworkBase>(&node);
        const auto* framework = std::get_if<FrameworkDeclaration>(&node);
        if (!base && !framework) continue;
        const auto& members = base ? base->members : framework->members;
        const auto& declaration_name = base
            ? base->class_name : framework->class_name;
        if (!declarations_in_file.insert(declaration_name).second) {
            report(base ? base->span : framework->span,
                   "Duplicate framework declaration '" + declaration_name +
                       "' in this file", "GNR1314");
        }
        const auto& declared_in = index.declaration_sources.at(declaration_name);
        if (declared_in.size() > 1 &&
            declared_in.contains(std::string{source_name})) {
            report(base ? base->span : framework->span,
                   "Duplicate framework declaration '" + declaration_name +
                       "' across project files", "GNR1314");
        }

        std::unordered_set<std::string> member_names;
        std::unordered_set<std::string> method_signatures;
        std::unordered_set<std::string> method_names;
        for (const auto member_index : members) {
            const auto& member = program.nodes[member_index];
            std::string name;
            SourceSpan span;
            const FrameworkMethod* framework_method =
                std::get_if<FrameworkMethod>(&member);
            const ControllerMethod* controller_method =
                std::get_if<ControllerMethod>(&member);

    check_member_declaration(context, project, member, framework_method, controller_method, name, span);

            const auto* parameters = framework_method
                ? &framework_method->parameters
                : controller_method ? &controller_method->parameters : nullptr;
            const auto* body = framework_method
                ? &framework_method->body
                : controller_method ? &controller_method->body : nullptr;
            if (!name.empty()) {
                if (parameters) {
                    std::string signature = name + "(";
                    for (const auto& parameter : *parameters) {
                        signature += parameter.type_name + ",";
                    }
                    signature += ")";
                    if (!method_signatures.insert(signature).second ||
                        member_names.contains(name)) {
                        report(span, "Duplicate member '" + name + "' in '" +
                                     declaration_name + "'", "GNR1301");
                    }
                    method_names.insert(name);
                } else if (!member_names.insert(name).second ||
                           method_names.contains(name)) {
                    report(span, "Duplicate member '" + name + "' in '" +
                                 declaration_name + "'", "GNR1301");
                }
            }
            if (!parameters) continue;

    check_method(context, program, members, global_values, declaration_name, framework_method, controller_method, parameters, body, span);
        }
    }

    for (const auto& node : program.nodes) {
        const auto* route = std::get_if<RouteDeclaration>(&node);
        if (!route) continue;
        const auto found = types.find(route->controller_name);
        if (project && project->closed_world && found == types.end()) {
            report(route->route_span, "Unknown controller '" +
                        route->controller_name + "'", "GNR1309");
        } else if (found != types.end() && found->second != FrameworkBaseKind::controller) {
            report(route->route_span, "Route target '" + route->controller_name +
                        "' is not a controller", "GNR1305");
        } else if (found != types.end() &&
                   (actions.find(route->controller_name) == actions.end() ||
                    !actions.at(route->controller_name).contains(route->action_name))) {
            report(route->route_span, "Controller '" + route->controller_name +
                        "' has no action '" + route->action_name + "'", "GNR1307");
        }
        if (route->has_middleware) {
            const auto middleware = types.find(route->middleware_type);
            if (middleware != types.end() &&
                middleware->second != FrameworkBaseKind::middleware) {
                report(route->middleware_span, "Route middleware '" +
                           route->middleware_type + "' is not middleware", "GNR1322");
            } else if (project && project->closed_world &&
                       middleware == types.end()) {
                report(route->middleware_span, "Unknown route middleware '" +
                           route->middleware_type + "'", "GNR1322");
            }
        }
    }
    return diagnostics;
}

} // namespace gungnir::language

