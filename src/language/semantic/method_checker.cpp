#include "internal.hpp"

namespace gungnir::language::semantic_internal {

// Infers the type of `expression` in the method being checked, reporting
// unknown names, invalid operands and calls.
auto MethodChecker::infer(const Expression& expression) -> Type {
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
    if (auto value = infer_list(expression)) return *value;
    if (expression.kind == ExpressionKind::object) {
        for (const auto& entry : expression.arguments)
            (void) infer(entry);
        return {TypeKind::map, "Data", false};
    }
    if (auto value = infer_subscript(expression)) return *value;
    if (expression.kind == ExpressionKind::entry ||
        expression.kind == ExpressionKind::subscript) {
        for (const auto& argument : expression.arguments)
            (void) infer(argument);
        return {};
    }
    if (auto value = infer_call(expression)) return *value;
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
    if (auto value = infer_binary(expression)) return *value;
    return {};
}

// Checks a statement list: bindings, assignments to immutable values, loop
// control, returns and nested blocks. `scope` holds the visible local types.
auto MethodChecker::check_body(
    const std::vector<MethodStatement>& statements,
    std::unordered_map<std::string, Type>& scope, unsigned loop_depth,
    std::unordered_set<std::string> declared_here,
    std::unordered_set<std::string> constants
) -> void {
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
}

} // namespace gungnir::language::semantic_internal
