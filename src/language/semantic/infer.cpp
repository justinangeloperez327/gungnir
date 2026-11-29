#include "internal.hpp"

namespace gungnir::language::semantic_internal {

// List literals: a common element type or list<Value>.
auto MethodChecker::infer_list(const Expression& expression) -> std::optional<Type> {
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
        return Type{TypeKind::list,
                mixed || expression.arguments.empty() ? "Value" : element,
                false};
    }
    return std::nullopt;
}

// Subscripts: list indexes must be integers, map keys strings.
auto MethodChecker::infer_subscript(const Expression& expression) -> std::optional<Type> {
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
        return Type{};
    }
    return std::nullopt;
}

// Calls: framework actions, helpers and member calls.
auto MethodChecker::infer_call(const Expression& expression) -> std::optional<Type> {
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
            return Type{};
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
        return Type{};
    }
    return std::nullopt;
}

// Binary operators: arithmetic, comparison, logic and assignment.
auto MethodChecker::infer_binary(const Expression& expression) -> std::optional<Type> {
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
        if (!lhs.known() || !rhs.known()) return Type{};
        const bool lhs_numeric = lhs.kind == TypeKind::integer ||
                                 lhs.kind == TypeKind::decimal;
        const bool rhs_numeric = rhs.kind == TypeKind::integer ||
                                 rhs.kind == TypeKind::decimal;
        if (op == "&&" || op == "||") {
            if (lhs.kind == TypeKind::boolean &&
                rhs.kind == TypeKind::boolean)
                return Type{TypeKind::boolean, "bool", false};
            report(expression.span, "Logical operands must be boolean", "GNR1316");
            return Type{};
        }
        if (op == "==" || op == "!=") {
            if (type_system.assignable(lhs, rhs) ||
                type_system.assignable(rhs, lhs))
                return Type{TypeKind::boolean, "bool", false};
            report(expression.span, "Incompatible comparison operands", "GNR1316");
            return Type{};
        }
        if (op == "<" || op == ">" || op == "<=" || op == ">=") {
            if ((lhs_numeric && rhs_numeric) ||
                (lhs.kind == TypeKind::string && rhs.kind == TypeKind::string))
                return Type{TypeKind::boolean, "bool", false};
            report(expression.span, "Incompatible comparison operands", "GNR1316");
            return Type{};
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
    return std::nullopt;
}

} // namespace gungnir::language::semantic_internal
