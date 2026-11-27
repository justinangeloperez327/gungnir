#include <gungnir/language/semantic.hpp>
#include <gungnir/language/type_system.hpp>

#include <string>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <variant>

namespace gungnir::language {

namespace {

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

} // namespace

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
    const auto resolve_type = [&](std::string_view name) {
        auto type = scalar_type(name);
        if (!type.known() && types.contains(std::string{name}))
            type = {TypeKind::named, std::string{name}, false};
        return type;
    };

    const auto report = [&](SourceSpan span, std::string message,
                            std::string code) {
        diagnostics.push_back(Diagnostic{
            DiagnosticLevel::error,
            SourceLocation{std::string{source_name}, span.line, span.column},
            std::move(message), std::move(code), {}
        });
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

            const auto check_type = [&](std::string type_name, SourceSpan location) {
                if (!index.closed_world) return;
                while (!type_name.empty() && (type_name.back() == '&' ||
                       type_name.back() == '*' || type_name.back() == ' ')) type_name.pop_back();
                static const std::unordered_set<std::string> native_types{
                    "void", "auto", "Response", "Request", "Next", "String", "Integer",
                    "Boolean", "Int64", "UInt64", "Double", "Json", "Data", "Value",
                    "Table", "std::string", "gungnir::Response", "gungnir::Request"
                };
                if (!resolve_type(type_name).known() &&
                    !native_types.contains(type_name) && !index.external_types.contains(type_name))
                    report(location, "Unknown type '" + type_name + "'", "GNR1326");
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
            std::function<Type(const Expression&)> infer =
                [&](const Expression& expression) -> Type {
                if (expression.kind == ExpressionKind::literal)
                    return type_system.infer_literal(expression.text);
                if (expression.kind == ExpressionKind::name) {
                    const auto found = local_types.find(expression.text);
                    if (found != local_types.end()) return found->second;
                    if (!global_values.contains(expression.text) &&
                        !types.contains(expression.text) &&
                        !index.external_types.contains(expression.text) &&
                        expression.text != "this" && expression.text != "nullptr")
                        report(expression.span, "Unknown value '" + expression.text + "'", "GNR1324");
                    return {};
                }
                if (expression.kind == ExpressionKind::list) {
                    std::string element;
                    bool mixed = false;
                    for (const auto& argument : expression.arguments) {
                        const auto type = infer(argument);
                        if (!type.known()) continue;
                        const auto element_name = type.kind == TypeKind::list
                            ? "list<" + type.name + ">" : type.name;
                        if (element.empty()) element = element_name;
                        else if (element != element_name) mixed = true;
                    }
                    return {TypeKind::list,
                            mixed || expression.arguments.empty() ? "Value" : element,
                            false};
                }
                if (expression.kind == ExpressionKind::object) {
                    for (const auto& entry : expression.arguments)
                        (void) infer(entry);
                    return {TypeKind::map, "Data", false};
                }
                if (expression.kind == ExpressionKind::subscript &&
                    expression.arguments.size() == 2) {
                    const auto container = infer(expression.arguments[0]);
                    const auto index_type = infer(expression.arguments[1]);
                    if (container.kind == TypeKind::list) {
                        if (index_type.known() && index_type.kind != TypeKind::integer)
                            report(expression.arguments[1].span,
                                   "List index must be an integer", "GNR1321");
                        return scalar_type(container.name);
                    }
                    if (container.kind == TypeKind::map && index_type.known() &&
                        index_type.kind != TypeKind::string) {
                        report(expression.arguments[1].span,
                               "Object key must be a string", "GNR1323");
                    }
                    return {};
                }
                if (expression.kind == ExpressionKind::entry ||
                    expression.kind == ExpressionKind::subscript) {
                    for (const auto& argument : expression.arguments)
                        (void) infer(argument);
                    return {};
                }
                if (expression.kind == ExpressionKind::call &&
                    !expression.arguments.empty()) {
                    const auto& callee = expression.arguments.front();
                    std::string owner = declaration_name;
                    std::string method_name;
                    if (callee.kind == ExpressionKind::name) {
                        method_name = callee.text;
                    } else if (callee.kind == ExpressionKind::member &&
                               callee.text == "::" &&
                               callee.arguments.size() == 2 &&
                               callee.arguments[0].kind == ExpressionKind::name &&
                               callee.arguments[1].kind == ExpressionKind::name) {
                        owner = callee.arguments[0].text;
                        method_name = callee.arguments[1].text;
                    }
                    const auto found = index.methods.find(owner + "::" + method_name);
                    if (method_name.empty() || found == index.methods.end()) {
                        static const std::unordered_set<std::string> builtins{
                            "text", "html", "json", "view", "redirect", "response", "abort",
                            "authorize", "sleep_for", "make_json", "make_value"
                        };
                        if (index.closed_world && callee.kind == ExpressionKind::name &&
                            !builtins.contains(method_name) &&
                            !index.external_functions.contains(method_name) &&
                            !types.contains(method_name) &&
                            !index.external_types.contains(method_name) &&
                            !local_types.contains(method_name))
                            report(callee.span, "Unknown function '" + method_name + "'", "GNR1325");
                        if (callee.kind == ExpressionKind::member &&
                            callee.text != "::" && !callee.arguments.empty())
                            (void) infer(callee.arguments.front());
                        for (std::size_t argument = 1;
                             argument < expression.arguments.size(); ++argument)
                            (void) infer(expression.arguments[argument]);
                        return {};
                    }
                    const auto count = expression.arguments.size() - 1;
                    bool matching_arity = false;
                    for (const auto& signature : found->second) {
                        if (signature.parameters.size() != count) continue;
                        matching_arity = true;
                        bool compatible = true;
                        for (std::size_t argument = 0; argument < count; ++argument) {
                            if (!type_system.assignable(
                                    resolve_type(signature.parameters[argument]),
                                    infer(expression.arguments[argument + 1]))) {
                                compatible = false;
                            }
                        }
                        if (compatible) return resolve_type(signature.return_type);
                    }
                    report(expression.span,
                           matching_arity ? "Call argument type mismatch" :
                                            "Call argument count mismatch",
                           matching_arity ? "GNR1318" : "GNR1317");
                    return {};
                }
                if (expression.kind == ExpressionKind::group &&
                    !expression.arguments.empty()) return infer(expression.arguments.front());
                if (expression.kind == ExpressionKind::unary &&
                    !expression.arguments.empty()) {
                    const auto operand = infer(expression.arguments.front());
                    if (expression.text == "!")
                        return operand.kind == TypeKind::boolean
                            ? Type{TypeKind::boolean, "bool", false} : Type{};
                    if (expression.text == "-" || expression.text == "+")
                        return operand.kind == TypeKind::integer ||
                               operand.kind == TypeKind::decimal ? operand : Type{};
                }
                if (expression.kind == ExpressionKind::binary &&
                    expression.arguments.size() == 2) {
                    const auto lhs = infer(expression.arguments[0]);
                    const auto rhs = infer(expression.arguments[1]);
                    const auto& op = expression.text;
                    if (op == "=") {
                        if (expression.arguments[0].kind == ExpressionKind::name &&
                            immutable_names.contains(expression.arguments[0].text)) {
                            report(expression.span, "Cannot assign to constant '" +
                                   expression.arguments[0].text + "'", "GNR1320");
                        }
                        if (lhs.known() && rhs.known() &&
                            !type_system.assignable(lhs, rhs))
                            report(expression.span, "Assignment type mismatch", "GNR1316");
                        return rhs;
                    }
                    if (!lhs.known() || !rhs.known()) return {};
                    const bool lhs_numeric = lhs.kind == TypeKind::integer ||
                                             lhs.kind == TypeKind::decimal;
                    const bool rhs_numeric = rhs.kind == TypeKind::integer ||
                                             rhs.kind == TypeKind::decimal;
                    if (op == "&&" || op == "||") {
                        if (lhs.kind == TypeKind::boolean &&
                            rhs.kind == TypeKind::boolean)
                            return {TypeKind::boolean, "bool", false};
                        report(expression.span, "Logical operands must be boolean", "GNR1316");
                        return {};
                    }
                    if (op == "==" || op == "!=") {
                        if (type_system.assignable(lhs, rhs) ||
                            type_system.assignable(rhs, lhs))
                            return {TypeKind::boolean, "bool", false};
                        report(expression.span, "Incompatible comparison operands", "GNR1316");
                        return {};
                    }
                    if (op == "<" || op == ">" || op == "<=" || op == ">=") {
                        if ((lhs_numeric && rhs_numeric) ||
                            (lhs.kind == TypeKind::string && rhs.kind == TypeKind::string))
                            return {TypeKind::boolean, "bool", false};
                        report(expression.span, "Incompatible comparison operands", "GNR1316");
                        return {};
                    }
                    if (op == "+" && lhs.kind == TypeKind::string &&
                        rhs.kind == TypeKind::string) return lhs;
                    if (lhs_numeric && rhs_numeric)
                        return lhs.kind == TypeKind::decimal || rhs.kind == TypeKind::decimal
                            ? Type{TypeKind::decimal, "decimal", false}
                            : lhs;
                    if (op == "+" || op == "-" || op == "*" || op == "/" ||
                        op == "%")
                        report(expression.span, "Arithmetic operands must be numeric", "GNR1316");
                }
                return {};
            };
            std::function<void(const std::vector<MethodStatement>&,
                               std::unordered_map<std::string, Type>&, unsigned,
                               std::unordered_set<std::string>,
                               std::unordered_set<std::string>)> check_body =
                [&](const std::vector<MethodStatement>& statements,
                    std::unordered_map<std::string, Type>& scope, unsigned loop_depth,
                    std::unordered_set<std::string> declared_here,
                    std::unordered_set<std::string> constants) {
            for (const auto& statement : statements) {
                if ((statement.kind == StatementKind::break_ ||
                     statement.kind == StatementKind::continue_) && loop_depth == 0) {
                    report(statement.span, "Loop control outside a loop", "GNR1313");
                }
                local_types = scope;
                immutable_names = constants;
                auto loop_scope = scope;
                auto loop_constants = constants;
                if (statement.kind == StatementKind::loop_ &&
                    statement.name == "for" &&
                    !statement.for_binding_name.empty()) {
                    if (statement.for_binding_immutable ||
                        !scope.contains(statement.for_binding_name)) {
                        const auto initial = infer(statement.for_binding_initializer);
                        loop_scope.insert_or_assign(statement.for_binding_name, initial);
                        if (statement.for_binding_immutable)
                            loop_constants.insert(statement.for_binding_name);
                    } else {
                        (void) infer(statement.for_parts.front());
                    }
                    local_types = loop_scope;
                    immutable_names = loop_constants;
                }
                const bool has_expression = statement.expression.span.end >
                                            statement.expression.span.begin;
                const Type value = has_expression ? infer(statement.expression) : Type{};
                if (statement.kind == StatementKind::loop_ &&
                    statement.name == "for" && statement.for_parts.size() == 3 &&
                    statement.for_parts[2].span.end >
                        statement.for_parts[2].span.begin)
                    (void) infer(statement.for_parts[2]);
                if (statement.kind == StatementKind::conditional ||
                    statement.kind == StatementKind::loop_) {
                    if (value.known() &&
                        value.kind != TypeKind::boolean) {
                        report(statement.expression.span,
                               "Control-flow condition must be boolean", "GNR1311");
                    }
                }
                if (!statement.declared_name.empty()) {
                    if (!declared_here.insert(statement.declared_name).second)
                        report(statement.span, "Duplicate local binding '" +
                               statement.declared_name + "'", "GNR1310");
                    check_type(statement.declared_type, statement.span);
                    const auto declared = resolve_type(statement.declared_type);
                    scope.insert_or_assign(statement.declared_name,
                        statement.declared_type == "auto" ? value : declared);
                    if (statement.declared_immutable) constants.insert(statement.declared_name);
                }
                if (statement.kind == StatementKind::binding &&
                    !statement.name.empty()) {
                    if (!declared_here.insert(statement.name).second) {
                        report(statement.span, "Duplicate local binding '" +
                               statement.name + "'", "GNR1310");
                    }
                    scope.insert_or_assign(statement.name, value);
                    constants.insert(statement.name);
                }
                if (!statement.children.empty()) {
                    auto nested = statement.kind == StatementKind::loop_ &&
                                  statement.name == "for" ? loop_scope : scope;
                    check_body(statement.children, nested,
                               loop_depth + (statement.kind == StatementKind::loop_),
                               {}, statement.kind == StatementKind::loop_ &&
                                   statement.name == "for" ? loop_constants : constants);
                }
                if (!statement.alternative.empty()) {
                    auto nested = scope;
                    check_body(statement.alternative, nested, loop_depth, {}, constants);
                }
                if (statement.kind != StatementKind::return_) continue;
                if (return_type == "void") {
                    if (has_expression)
                        report(statement.span,
                               "Void method cannot return a value", "GNR1304");
                } else if (!has_expression) {
                    report(statement.span,
                           "Non-void method must return a value", "GNR1312");
                } else if (value.known() &&
                           !type_system.assignable(resolve_type(return_type), value)) {
                    report(statement.span,
                           "Return value does not match '" + return_type +
                               "'", "GNR1306");
                }
            }
            };
            auto method_scope = local_types;
            check_body(*body, method_scope, 0, parameter_names, {});
            // A loop may never run; only an unconditional return or both
            // branches of a conditional guarantee a returned value.
            std::function<bool(const std::vector<MethodStatement>&)> returns_on_all_paths =
                [&](const std::vector<MethodStatement>& statements) {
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
                };
            if (return_type != "void" &&
                !returns_on_all_paths(*body)) {
                report(span, "Non-void method may finish without returning a value",
                       "GNR1319");
            }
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

