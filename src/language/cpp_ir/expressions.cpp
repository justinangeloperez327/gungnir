#include "internal.hpp"

namespace gungnir::language {

auto CppIrLoweringRenderer::appended(const DeclarationSyntax& declaration, std::string_view name) const -> bool {
    for (const auto& metadata : declaration.metadata)
        if (metadata.name == "appends")
            for (auto id : s.expressions[metadata.value].operands)
                if (s.expressions[id].text == name) return true;
    return false;
}

auto CppIrLoweringRenderer::tracked_update(SyntaxId target, std::string operation) -> std::string {
    const auto& resolution = p.expressions()[target];
    const auto value = p.types()[symbol(resolution.symbol).type].optional && !p.types()[resolution.type].optional
        ? "gnr_value.value()" : "gnr_value";
    return expr(target, true, true) + ".mutate([&](auto& gnr_value) { return " + value + operation + "; })";
}

auto CppIrLoweringRenderer::convert(std::string value, TypeId target, TypeId source) const -> std::string {
    if (target == source) return value;
    if (p.types()[source].name == "null") return p.types()[target].optional ? "std::nullopt" : "gungnir::Json{nullptr}";
    const auto& t = p.types()[target];
    if (t.name == "Json" || t.name == "Data" || t.name == "Value") return "gungnir::http::make_json(" + value + ")";
    if (t.name == "Decision" && p.types()[source].name == "bool") return "gungnir::auth::Decision{" + value + ", {}}";
    return type(target) + "(" + value + ")";
}

auto CppIrLoweringRenderer::expr(SyntaxId id, bool raw, bool optional_storage) -> std::string {
    if (id == invalid_id) return {};
    const auto& e = s.expressions.at(id); const auto& r = p.expressions().at(id);
    auto child = [&](std::size_t i) { return expr(e.operands.at(i)); };
    switch (e.kind) {
    case SyntaxExpressionKind::literal:
        if (e.literal_type == "string") return "gungnir::String{" + quote(e.text) + ", " + std::to_string(e.text.size()) + "}";
        if (e.literal_type == "null") return "nullptr";
        return type(r.type) + "(" + e.text + ")";
    case SyntaxExpressionKind::name: { auto value = access(r.symbol,raw); if (!optional_storage && p.types()[symbol(r.symbol).type].optional && !p.types()[r.type].optional) value += ".value()"; return value; }
    case SyntaxExpressionKind::member: {
        if (e.literal_type == "::" && r.symbol != invalid_id && symbol(r.symbol).cpp_name.starts_with("::")) return access(r.symbol,raw);
        const auto& receiver = p.expressions()[e.operands[0]];
        const bool injection = receiver.symbol != invalid_id && symbol(receiver.symbol).kind == ResolvedSymbolKind::injection;
        auto value = child(0) + (injection ? "->" : e.literal_type == "::" ? "::" : ".") + symbol(r.symbol).cpp_name;
        if (!raw && model_fields.contains(r.symbol)) value += ".get()";
        if (e.literal_type == "?.") { const auto base = child(0); value = "([&]() -> " + type(r.type) + " { auto gnr_optional = " + base + "; if (!gnr_optional) return std::nullopt; return gnr_optional->" + symbol(r.symbol).cpp_name + (model_fields.contains(r.symbol) ? ".get()" : "") + "; }())"; }
        return value;
    }
    case SyntaxExpressionKind::await_: return "(co_await " + child(0) + ")";
    case SyntaxExpressionKind::unary:
        if ((e.text == "post++" || e.text == "post--" || e.text == "++" || e.text == "--") && model_fields.contains(p.expressions()[e.operands[0]].symbol)) {
            if (e.text.starts_with("post")) return tracked_update(e.operands[0], e.text.substr(4));
            const auto target = e.operands[0];
            const auto& resolution = p.expressions()[target];
            const auto value = p.types()[symbol(resolution.symbol).type].optional && !p.types()[resolution.type].optional ? "gnr_value.value()" : "gnr_value";
            return expr(target,true,true) + ".mutate([&](auto& gnr_value) { return " + e.text + value + "; })";
        }
        return e.text.starts_with("post") ? "(" + child(0) + e.text.substr(4) + ")" : "(" + e.text + child(0) + ")";
    case SyntaxExpressionKind::binary:
        if (e.text == "==" || e.text == "!=") {
            const bool left_null = s.expressions[e.operands[0]].literal_type == "null";
            const bool right_null = s.expressions[e.operands[1]].literal_type == "null";
            const auto lhs = left_null ? "std::nullopt" : expr(e.operands[0], false, right_null);
            const auto rhs = right_null ? "std::nullopt" : expr(e.operands[1], false, left_null);
            return "(" + std::string(lhs) + " " + e.text + " " + rhs + ")";
        }
        if (e.text == "=" || e.text == "+=" || e.text == "-=" || e.text == "*=" || e.text == "/=") {
            // Plain assignment initializes the Field wrapper; compound
            // updates use the contained value after optional narrowing.
            if (e.text != "=" && model_fields.contains(p.expressions()[e.operands[0]].symbol))
                return tracked_update(e.operands[0], " " + e.text + " " + convert(child(1),r.type,p.expressions()[e.operands[1]].type));
            const bool plain_assignment = e.text == "=";
            return "(" + expr(e.operands[0],plain_assignment,plain_assignment) + " " + e.text + " " + convert(child(1),r.type,p.expressions()[e.operands[1]].type) + ")";
        }
        if (e.text == "??") return "([&]() -> " + type(r.type) + " { auto gnr_optional = " + child(0) + "; if (gnr_optional) return *gnr_optional; return " + child(1) + "; }())";
        return "(" + expr(e.operands[0],e.text == "=" || (e.text.ends_with("=" ) && e.text.size() == 2 && e.text != "==" && e.text != "!=" && e.text != "<=" && e.text != ">=")) + " " + e.text + " " + child(1) + ")";
    case SyntaxExpressionKind::conditional: return "(" + child(0) + " ? " + convert(child(1),r.type,p.expressions()[e.operands[1]].type) + " : " + convert(child(2),r.type,p.expressions()[e.operands[2]].type) + ")";
    case SyntaxExpressionKind::subscript: { const auto name = p.types()[p.expressions()[e.operands[0]].type].name; return name == "Json" || name == "Data" ? "gungnir::language::runtime::lookup(" + child(0) + "," + child(1) + ")" : child(0) + ".at(" + child(1) + ")"; }
    case SyntaxExpressionKind::list: {
        std::string result = type(r.type) + "{"; for (std::size_t i = 0; i < e.operands.size(); ++i) { if (i) result += ","; result += convert(child(i),p.types()[r.type].arguments[0],p.expressions()[e.operands[i]].type); } return result + "}";
    }
    case SyntaxExpressionKind::object: {
        std::string result = "gungnir::Json::object({"; for (std::size_t i = 0; i < e.operands.size(); ++i) { if (i) result += ","; result += "{" + quote(e.argument_names[i]) + ",gungnir::http::make_json(" + child(i) + ")}"; } return result + "})";
    }
    case SyntaxExpressionKind::lambda: {
        const auto saved = captured; std::string result = "[";
        for (std::size_t i = 0; i < r.captures.size(); ++i) { if (i) result += ','; auto cap = r.captures[i]; result += "gnr_capture_" + std::to_string(cap) + " = " + access(cap); }
        result += "](";
        for (std::size_t i = 0; i < r.parameters.size(); ++i) { if (i) result += ','; const auto& parameter = symbol(r.parameters[i]); result += type(parameter.type) + (p.types()[parameter.type].name == "Column" ? "& " : " ") + parameter.cpp_name; }
        result += ") -> " + type(p.types()[r.type].arguments.back()) + " {\n";
        for (auto cap : r.captures) captured.insert(cap);
        const auto previous_async = async; const auto previous_return = return_type; return_type = p.types()[r.type].arguments.back(); async = false; for (auto statement : e.body) result += stmt(statement); async = previous_async; return_type = previous_return; captured = saved; return result + "}";
    }
    case SyntaxExpressionKind::call: {
        const auto& callable = symbol(r.symbol); const auto& callee = s.expressions[e.operands[0]];
        if (callable.cpp_name == "gungnir::language::runtime::abort_request")
            return callable.cpp_name + "(" + child(1) + "," + (e.operands.size() > 2 ? child(2) : "gungnir::String{}") + "," + quote(e.origin.file) + "," + std::to_string(e.origin.line) + ")";
        std::string target = callable.cpp_name, receiver;
        if (callable.owner != invalid_id && p.types()[symbol(callable.owner).type].name == "Next")
            return access(callable.owner) + "(" + expr(e.operands.at(1)) + ")";
        if (callable.owner != invalid_id && (symbol(callable.owner).kind == ResolvedSymbolKind::local || symbol(callable.owner).kind == ResolvedSymbolKind::parameter)) target = access(callable.owner);
        bool receiver_argument = false;
        if (callee.kind == SyntaxExpressionKind::member) {
            const auto receiver_id = r.receiver_expression == invalid_id ? callee.operands[0] : r.receiver_expression;
            const auto rr = p.expressions()[receiver_id]; const auto& sr = s.expressions[receiver_id];
            const bool is_static = sr.kind == SyntaxExpressionKind::name && rr.symbol != invalid_id && (symbol(rr.symbol).kind == ResolvedSymbolKind::declaration || symbol(rr.symbol).kind == ResolvedSymbolKind::builtin);
            const bool injection = rr.symbol != invalid_id && symbol(rr.symbol).kind == ResolvedSymbolKind::injection;
            if (!target.starts_with("gungnir::") && !target.starts_with("::")) {
                if (is_static) target = expr(callee.operands[0]) + "::" + target;
                else {
                    receiver = expr(receiver_id);
                    const auto base = "gungnir::language::runtime::receiver(std::get<0>(gnr_values))";
                    target = (p.types()[rr.type].name == "Session"
                        ? "gungnir::language::runtime::session_receiver(" + std::string{base} + ")."
                        : std::string{base} + (injection ? "->" : ".")) + target;
                }
            } else if (callable.receives_receiver || (target.starts_with("gungnir::language::runtime::") && (callable.name == "map" || callable.name == "filter" || callable.name == "each"))) { receiver = expr(receiver_id); receiver_argument = true; }
        }
        // Braced tuple construction fixes evaluation order, including await
        // expressions, before named arguments are reordered for the call.
        std::string tuple = "std::tuple{";
        if (!receiver.empty()) tuple += "gungnir::language::runtime::hold_receiver(" + receiver + ")";
        for (std::size_t i = 1; i < e.operands.size(); ++i) {
            if (tuple.back() != '{') tuple += ',';
            auto value = child(i);
            if (p.types()[p.expressions()[e.operands[i]].type].name == "Callable")
                value = "gungnir::language::runtime::hold_callable(" + value + ")";
            tuple += value;
        }
        tuple += '}';
        std::string arguments = receiver_argument ? "gungnir::language::runtime::receiver(std::get<0>(gnr_values))" : "";
        TypeId orm_model = invalid_id;
        if (callable.kind == ResolvedSymbolKind::builtin && callee.kind == SyntaxExpressionKind::member) {
            const auto receiver_type = p.expressions()[callee.operands[0]].type;
            if (p.types()[receiver_type].name == "Query" || p.types()[receiver_type].name == "Collection") orm_model = p.types()[receiver_type].arguments[0];
            else for (std::size_t d = 0; d < s.declarations.size(); ++d)
                if (s.declarations[d].kind == DeclarationKind::model && symbol(p.declarations()[d].symbol).type == receiver_type)
                    orm_model = receiver_type;
        }
        for (std::size_t i = 0; i < r.argument_order.size(); ++i) {
            const auto index = r.argument_order[i];
            if (index == invalid_id && callable.defaults[i] == invalid_id-1) continue;
            if (!arguments.empty()) arguments += ',';
            if (index == invalid_id) arguments += expr(callable.defaults[i]);
            else {
                auto value = convert("std::get<" + std::to_string(index + (receiver.empty() ? 0 : 1)) + ">(gnr_values)",r.argument_conversions[i],p.expressions()[e.operands[index+1]].type);
                if (orm_model != invalid_id) {
                    if ((callable.name == "create" || callable.name == "update" || callable.name == "firstOrCreate" || callable.name == "updateOrCreate" || callable.name == "fill" || callable.name == "forceFill") && p.types()[p.expressions()[e.operands[index+1]].type].name == "Json")
                        value = "gungnir::language::runtime::attributes<" + type(orm_model) + ">(" + value + ")";
                    if (callable.name == "createMany") value = "gungnir::language::runtime::attribute_rows<" + type(orm_model) + ">(" + value + ")";
                    if (callable.name == "findMany") value = "gungnir::language::runtime::attribute_values(" + value + ")";
                    if (callable.name == "orderBy" && i == 1) value = "gungnir::language::runtime::sort_direction(" + value + ")";
                    if ((callable.name == "where" || callable.name == "orWhere") && r.argument_order.size() == 3 && i == 1) value = "gungnir::language::runtime::comparison(" + value + ")";
                    if ((callable.name == "whereIn" || callable.name == "whereNotIn") && i == 1) value = "gungnir::language::runtime::attribute_values(" + value + ")";
                    if (callable.name == "paginate" || callable.name == "limit" || callable.name == "offset" || callable.name == "take" || callable.name == "skip" || callable.name == "at" || callable.name == "chunk") value = "gungnir::language::runtime::query_size(" + value + (callable.name == "paginate" || callable.name == "chunk" ? ", true" : "") + ")";
                    if (((callable.name == "where" || callable.name == "orWhere") && i == r.argument_order.size()-1) || ((callable.name == "find" || callable.name == "findOrFail") && !callable.receives_receiver)) value = "gungnir::model::to_value(" + value + ")";
                }
                arguments += value;
            }
        }
        if (callable.cpp_name == "gungnir::language::runtime::make_error") arguments += "," + quote(e.origin.file) + "," + std::to_string(e.origin.line);
        auto invocation = target + "(" + arguments + ")";
        if (!callable.asynchronous && p.types()[r.type].name == "string" && !p.types()[r.type].optional) invocation = "gungnir::String(" + invocation + ")";
        // Queries and loaded values must outlive temporary receivers.
        // Schema definitions refer to objects owned by the enclosing
        // Table callback; preserve those references for chained modifiers.
        const auto& result_name = p.types()[r.type].name;
        const bool schema_reference = result_name == "ColumnDefinition" ||
            result_name == "IndexDefinition" || result_name == "ForeignKeyDefinition";
        const auto result_type = callable.asynchronous || schema_reference ? "decltype(auto)" : type(r.type);
        return "([&](auto&& gnr_values) -> " + result_type + " { return " + invocation + "; }(" + tuple + "))";
    }
    }
    return {};
}

auto CppIrLoweringRenderer::iteration_range(SyntaxId id) -> std::string {
    const auto value = expr(id);
    // Map bindings have the key type in the validated program.
    return p.types()[p.expressions()[id].type].name == "Map"
        ? "std::views::keys(" + value + ")" : value;
}

auto CppIrLoweringRenderer::ir_expression_kind(
    SyntaxExpressionKind kind
) -> CppIrExpressionKind {
    switch (kind) {
    case SyntaxExpressionKind::literal:
        return CppIrExpressionKind::literal;
    case SyntaxExpressionKind::name:
        return CppIrExpressionKind::name;
    case SyntaxExpressionKind::member:
        return CppIrExpressionKind::member;
    case SyntaxExpressionKind::call:
        return CppIrExpressionKind::call;
    case SyntaxExpressionKind::unary:
        return CppIrExpressionKind::unary;
    case SyntaxExpressionKind::binary:
        return CppIrExpressionKind::binary;
    case SyntaxExpressionKind::subscript:
        return CppIrExpressionKind::subscript;
    case SyntaxExpressionKind::list:
        return CppIrExpressionKind::list;
    case SyntaxExpressionKind::object:
        return CppIrExpressionKind::object;
    case SyntaxExpressionKind::lambda:
        return CppIrExpressionKind::lambda;
    case SyntaxExpressionKind::await_:
        return CppIrExpressionKind::await_;
    case SyntaxExpressionKind::conditional:
        return CppIrExpressionKind::conditional;
    }
    throw std::logic_error("Unknown syntax expression kind");
}

auto CppIrLoweringRenderer::ir_source(const Origin& origin) -> CppIrSource {
    return CppIrSource{
        origin.file,
        origin.line,
        origin.column
    };
}

auto CppIrLoweringRenderer::lower_expression(
    CppIrProject& ir,
    SyntaxId id,
    bool raw) -> CppIrId {
    if (id == invalid_id) {
        return invalid_cpp_ir_id;
    }

    const auto& syntax = s.expressions.at(id);
    const auto& resolution = p.expressions().at(id);

    CppIrExpression node;
    node.kind = ir_expression_kind(syntax.kind);
    node.type = CppIrType{type(resolution.type)};
    node.spelling = expr(id, raw);

    const auto result_id = ir.expressions.size();
    ir.expressions.push_back(std::move(node));

    for (auto operand : syntax.operands) {
        // Recursive lowering may grow ir.expressions and reallocate its
        // storage. Compute the child first, then reacquire the parent by
        // ID instead of holding a subobject reference across recursion.
        const auto lowered_operand =
            lower_expression(ir, operand);
        ir.expressions[result_id].operands.push_back(
            lowered_operand
        );
    }

    if (syntax.kind == SyntaxExpressionKind::lambda) {
        const auto saved_captured = captured;
        const auto saved_async = async;
        const auto saved_return = return_type;

        for (auto capture : resolution.captures) {
            captured.insert(capture);
        }

        async = false;
        return_type =
            p.types()[resolution.type].arguments.back();

        for (auto statement : syntax.body) {
            const auto lowered_statement =
                lower_statement(ir, statement);
            ir.expressions[result_id].body.push_back(
                lowered_statement
            );
        }

        captured = saved_captured;
        async = saved_async;
        return_type = saved_return;
    }

    return result_id;
}

auto CppIrLoweringRenderer::lower_conversion(
    CppIrProject& ir,
    SyntaxId id,
    TypeId target
) -> CppIrId {
    if (id == invalid_id) {
        return invalid_cpp_ir_id;
    }

    const auto source = p.expressions().at(id).type;
    const auto value = lower_expression(ir, id);

    if (target == invalid_id || target == source) {
        return value;
    }

    CppIrExpression converted;
    converted.kind = CppIrExpressionKind::conversion;
    converted.type = CppIrType{type(target)};
    converted.spelling = convert(
        ir.expressions[value].spelling,
        target,
        source
    );
    converted.operands.push_back(value);

    const auto converted_id = ir.expressions.size();
    ir.expressions.push_back(std::move(converted));
    return converted_id;
}

auto CppIrLoweringRenderer::params(const CallableSyntax& method,const CallableResolution& resolved,bool defaults) -> std::string {
    std::string result; const auto& fn = symbol(resolved.symbol);
    for (std::size_t i = 0; i < method.parameters.size(); ++i) { if (i) result += ','; result += type(fn.parameters[i]) + (p.types()[fn.parameters[i]].name == "Request" ? "& " : " ") + method.parameters[i].name; if (defaults && method.parameters[i].default_value != invalid_id) result += " = " + expr(method.parameters[i].default_value); } return result;
}


} // namespace gungnir::language
