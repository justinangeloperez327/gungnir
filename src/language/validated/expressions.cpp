#include "internal.hpp"

namespace gungnir::language {

auto ValidationEngine::expression(SyntaxId id, std::optional<TypeId> expected) -> TypeId {
    if (id == invalid_id) return type_id("void");
    const auto e = v.syntax_.expressions.at(id); auto& info = v.expressions_[id];
    auto set = [&](TypeId type, SymbolId symbol_id = invalid_id) { info.type = type; info.symbol = symbol_id; return type; };
    if (e.kind == SyntaxExpressionKind::literal) return set(type_id(e.literal_type));
    if (e.kind == SyntaxExpressionKind::name) {
        const auto symbol_id = visible(e.text, e.origin); if (symbol_id == invalid_id) return set(type_id("Value"));
        if (v.symbols_[symbol_id].kind == ResolvedSymbolKind::builtin && error_type(v.symbols_[symbol_id].type))
            report(e.origin,"Construct Error(\"message\") or obtain an error from a catch clause", "GNR2380");
        if (v.symbols_[symbol_id].type == type_id("Route")) report(e.origin,"Route is a static API, not a value", "GNR2320");
        if (v.symbols_[symbol_id].kind == ResolvedSymbolKind::builtin && v.symbols_[symbol_id].name == "Validator") report(e.origin,"Construct a validation registry with Validator::make()", "GNR2330");
        if (v.symbols_[symbol_id].kind == ResolvedSymbolKind::builtin && (v.symbols_[symbol_id].name == "UploadedFile" || v.symbols_[symbol_id].name == "ValidationResult")) report(e.origin,"Obtain upload and validation-result values through their request or validation APIs", "GNR2330");
        if (v.symbols_[symbol_id].kind == ResolvedSymbolKind::builtin && (v.symbols_[symbol_id].name == "Events" || v.symbols_[symbol_id].name == "Queue" || v.symbols_[symbol_id].name == "Scheduler" || v.symbols_[symbol_id].name == "ScheduledTask")) report(e.origin,"Obtain background services through injection or application bootstrap", "GNR2340");
        if (v.symbols_[symbol_id].kind == ResolvedSymbolKind::builtin && (v.symbols_[symbol_id].name == "Config" || v.symbols_[symbol_id].name == "Logger" || v.symbols_[symbol_id].name == "Telemetry" || v.symbols_[symbol_id].name == "Span")) report(e.origin,"Obtain application services through injection and spans through Telemetry", "GNR2350");
        if (v.symbols_[symbol_id].kind == ResolvedSymbolKind::builtin && (v.symbols_[symbol_id].name == "Mail" || v.symbols_[symbol_id].name == "PendingMail" || v.symbols_[symbol_id].name == "Notifications")) report(e.origin,"Obtain delivery services through injection and pending mail through Mail.to", "GNR2360");
        const auto& value = v.symbols_[symbol_id]; return set(value.kind == ResolvedSymbolKind::callable ? type_id("Callable") : narrowed.contains(symbol_id) ? unoptional(value.type) : value.type, symbol_id);
    }
    if (e.kind == SyntaxExpressionKind::member) {
        if (e.literal_type == "::") {
            const auto& receiver = v.syntax_.expressions[e.operands[0]];
            if (receiver.kind == SyntaxExpressionKind::name) {
                const auto qualified = visible(receiver.text + "::" + e.text, e.origin, false);
                if (qualified != invalid_id) { v.expressions_[e.operands[0]] = {type_id("Callable"),builtin(receiver.text,receiver.text,type_id("Callable"))}; return set(v.symbols_[qualified].type, qualified); }
            }
        }
        const auto receiver = expression(e.operands[0]);
        if (type(receiver).optional && e.literal_type != "?.") report(e.origin, "Optional receiver requires safe access or a null guard");
        auto symbol_id = member(unoptional(receiver), e.text, e.origin);
        if (symbol_id == invalid_id) return set(type_id("Value"));
        auto result = v.symbols_[symbol_id].type; if (e.literal_type == "?.") result = optional(result);
        return set(result, symbol_id);
    }
    if (e.kind == SyntaxExpressionKind::call) return call(id, expected);
    if (e.kind == SyntaxExpressionKind::await_) {
        if (!async_context) report(e.origin, "await requires an async callable", "GNR2210");
        awaited_calls.insert(e.operands[0]);
        const auto value = expression(e.operands[0]); const auto callee = v.expressions_[e.operands[0]].symbol;
        if (v.syntax_.expressions[e.operands[0]].kind != SyntaxExpressionKind::call || callee == invalid_id || !v.symbols_[callee].asynchronous) report(e.origin, "await operand is not an async call", "GNR2211");
        return set(value, callee);
    }
    if (e.kind == SyntaxExpressionKind::list) {
        TypeId element = expected && !type(*expected).arguments.empty() ? type(*expected).arguments[0] : invalid_id;
        for (auto argument : e.operands) { const auto item = expression(argument, element == invalid_id ? std::nullopt : std::optional{element}); if (element == invalid_id) element = item; else if (!assignable(element, item)) { if (contains_session(element) || contains_session(item)) report(e.origin, "Session handles cannot be mixed with serialized values"); else if (contains_auth_api(element) || contains_auth_api(item)) report(e.origin,"Authentication APIs cannot be mixed with serialized values"); else if (contains_service(element) || contains_service(item)) report(e.origin,"Application services cannot be mixed with serialized values"); else if (!json_compatible(element) || !json_compatible(item)) report(e.origin,"Opaque values cannot be mixed with serialized values"); element = type_id("Value"); } }
        return set(sequence("List", element == invalid_id ? type_id("Value") : element));
    }
    if (e.kind == SyntaxExpressionKind::object) {
        std::unordered_set<std::string> keys;
        for (std::size_t i = 0; i < e.operands.size(); ++i) { if (!keys.insert(e.argument_names[i]).second) report(e.origin, "Duplicate object key '" + e.argument_names[i] + "'"); const auto item = expression(e.operands[i]); if (contains_session(item)) report(e.origin, "Session handles cannot be serialized; use session values explicitly"); else if (contains_auth_api(item)) report(e.origin,"Authentication APIs cannot be serialized"); else if (contains_service(item)) report(e.origin,"Application services cannot be serialized"); else if (!json_compatible(item)) report(e.origin,"Object values must be JSON-compatible data"); }
        return set(type_id("Json"));
    }
    if (e.kind == SyntaxExpressionKind::lambda) return lambda(id, expected);
    if (e.kind == SyntaxExpressionKind::subscript) {
        const auto container = expression(e.operands[0]), key = expression(e.operands[1]);
        if (type(container).optional) report(e.origin, "Optional indexing requires a null guard");
        if ((type(container).name == "List" || type(container).name == "Collection") && key == type_id("int")) return set(type(container).arguments[0]);
        if (type(container).name == "Map" && key == type_id("string")) return set(type(container).arguments[1]);
        if ((type(container).name == "Json" || type(container).name == "Data") && key == type_id("string")) return set(type_id("Json"));
        report(e.origin, "Invalid subscript type"); return set(type_id("Value"));
    }
    if (e.kind == SyntaxExpressionKind::unary) {
        const auto operand = expression(e.operands[0]);
        if (e.text == "!") { if (operand != type_id("bool")) report(e.origin, "Logical negation requires bool"); return set(type_id("bool")); }
        if (!numeric(operand)) report(e.origin, "Numeric unary operator requires a number");
        if (e.text.starts_with("post")) writable(e.operands[0], false);
        return set(operand);
    }
    if (e.kind == SyntaxExpressionKind::conditional) {
        if (expression(e.operands[0]) != type_id("bool")) report(e.origin, "Conditional expression requires bool");
        const auto yes = expression(e.operands[1], expected), no = expression(e.operands[2], expected);
        const auto common = common_type(yes, no);
        if (!common) {
            report(e.origin, "Conditional branches have incompatible types");
            return set(type_id("Value"));
        }
        return set(*common);
    }
    const auto lhs = expression(e.operands[0]);
    if (e.text == "??") {
        std::function<bool(SyntaxId)> contains_await = [&](SyntaxId candidate) { const auto& node = v.syntax_.expressions[candidate]; if (node.kind == SyntaxExpressionKind::await_) return true; if (node.kind == SyntaxExpressionKind::lambda) return false; for (auto child : node.operands) if (contains_await(child)) return true; return false; };
        if (contains_await(e.operands[0]) || contains_await(e.operands[1]))
            report(e.origin, "await in null coalescing requires a separate binding");
        if (!type(lhs).optional)
            report(e.origin, "Null coalescing requires an optional value");
        const auto base = unoptional(lhs);
        if (!assignable(base, expression(e.operands[1], base)))
            report(e.origin, "Incompatible coalescing value");
        return set(base);
    }
    TypeId assignment_target = lhs;
    if (e.text == "=") {
        const auto target_symbol = v.expressions_[e.operands[0]].symbol;
        const auto& target_syntax = v.syntax_.expressions[e.operands[0]];
        if (target_symbol != invalid_id &&
            (target_syntax.kind == SyntaxExpressionKind::name ||
             target_syntax.kind == SyntaxExpressionKind::member)) {
            assignment_target = v.symbols_[target_symbol].type;
        }
    }
    const auto rhs = expression(e.operands[1], e.text == "=" ? assignment_target : lhs);
    if (e.text == "=" || e.text == "+=" || e.text == "-=" || e.text == "*=" || e.text == "/=") {
        writable(e.operands[0], e.text == "=");
        if (e.text != "=" && !(numeric(lhs) && numeric(rhs)) && !(e.text == "+=" && lhs == type_id("string") && rhs == lhs))
            report(e.origin,"Compound assignment requires compatible numeric or string operands");
        if (!assignable(e.text == "=" ? assignment_target : lhs, rhs)) report(e.origin, "Assignment type mismatch");
        return set(e.text == "=" ? assignment_target : lhs);
    }
    if (e.text == "&&" || e.text == "||") { if (lhs != type_id("bool") || rhs != type_id("bool")) report(e.origin, "Logical operands must be bool"); return set(type_id("bool")); }
    if (e.text == "==" || e.text == "!=") {
        const auto nullable_storage = [&](std::size_t operand, TypeId actual) {
            const auto operand_id = e.operands[operand];
            const auto symbol = v.expressions_[operand_id].symbol;
            return v.syntax_.expressions[operand_id].kind == SyntaxExpressionKind::name &&
                symbol != invalid_id && type(v.symbols_[symbol].type).optional
                ? v.symbols_[symbol].type : actual;
        };
        const auto left = type(rhs).name == "null" ? nullable_storage(0, lhs) : lhs;
        const auto right = type(lhs).name == "null" ? nullable_storage(1, rhs) : rhs;
        if (!(numeric(unoptional(left)) && numeric(unoptional(right))) && unoptional(left) != type_id("string") && unoptional(left) != type_id("bool") && type(left).name != "null" && type(right).name != "null") report(e.origin,"Equality is supported for scalar and optional scalar values");
        if (!assignable(left, right) && !assignable(right, left)) report(e.origin, "Incompatible equality operands");
        return set(type_id("bool"));
    }
    if (e.text == "<" || e.text == ">" || e.text == "<=" || e.text == ">=") { if (!(numeric(lhs) && numeric(rhs)) && !(lhs == type_id("string") && rhs == lhs)) report(e.origin, "Incompatible comparison operands"); return set(type_id("bool")); }
    if (e.text == "+" && lhs == type_id("string") && rhs == lhs) return set(lhs);
    if (!numeric(lhs) || !numeric(rhs)) {
        report(e.origin, "Arithmetic operands must be numbers");
        return set(type_id("Value"));
    }
    if (e.text == "%" && (lhs != type_id("int") || rhs != lhs)) report(e.origin, "Remainder operands must be integers");
    const auto common = common_type(lhs, rhs);
    if (!common || !numeric(*common)) {
        report(e.origin, "Mixed numeric operands require an explicit conversion");
        return set(type_id("Value"));
    }
    return set(*common);
}

auto ValidationEngine::immutable_value(SyntaxId id) const -> bool {
    const auto& expression = v.syntax_.expressions[id];
    const auto symbol = v.expressions_[id].symbol;
    if (expression.kind == SyntaxExpressionKind::name ||
        expression.kind == SyntaxExpressionKind::member) {
        if (symbol != invalid_id && (v.symbols_[symbol].immutable ||
            (const_model_accessor && v.symbols_[symbol].kind == ResolvedSymbolKind::field && v.symbols_[symbol].owner == current_owner))) return true;
        // Arrow captures are immutable value copies, even for outer lets.
        if (expression.kind == SyntaxExpressionKind::name &&
            symbol != invalid_id && !capture_starts.empty() &&
            symbol < capture_starts.back()) return true;
    }
    if (expression.kind == SyntaxExpressionKind::member ||
        expression.kind == SyntaxExpressionKind::subscript) {
        const auto receiver = expression.operands[0];
        const auto receiver_symbol = v.expressions_[receiver].symbol;
        // Injected shared pointers retain access to their mutable service.
        if (receiver_symbol != invalid_id &&
            v.symbols_[receiver_symbol].kind == ResolvedSymbolKind::injection)
            return false;
        return immutable_value(receiver);
    }
    return false;
}

auto ValidationEngine::writable(SyntaxId id, bool invalidate_narrowing) -> void {
    const auto& expression = v.syntax_.expressions[id]; const auto symbol = v.expressions_[id].symbol;
    if (expression.kind != SyntaxExpressionKind::name && expression.kind != SyntaxExpressionKind::member && expression.kind != SyntaxExpressionKind::subscript) report(expression.origin, "Assignment requires a writable target");
    if (immutable_value(id)) report(expression.origin, "Cannot modify an immutable binding or value capture", "GNR2208");
    if (invalidate_narrowing && expression.kind == SyntaxExpressionKind::name && symbol != invalid_id) narrowed.erase(symbol);
}

auto ValidationEngine::integer_constant(SyntaxId id) const -> std::optional<long long> {
    const auto& value = v.syntax_.expressions[id];
    std::string text = value.text;
    if (value.kind == SyntaxExpressionKind::unary && value.text == "-" && value.operands.size() == 1) {
        const auto& operand = v.syntax_.expressions[value.operands[0]];
        if (operand.kind != SyntaxExpressionKind::literal || operand.literal_type != "int") return std::nullopt;
        text = "-" + operand.text;
    } else if (value.kind != SyntaxExpressionKind::literal || value.literal_type != "int") return std::nullopt;
    if (text.ends_with("LL")) text.resize(text.size()-2);
    long long result{}; const auto parsed = std::from_chars(text.data(), text.data()+text.size(), result);
    return parsed.ec == std::errc{} && parsed.ptr == text.data()+text.size() ? std::optional{result} : std::nullopt;
}

auto ValidationEngine::background_declaration(TypeId id, DeclarationKind kind) -> bool {
    const auto owner = owner_of(id);
    return !type(id).optional && owner != invalid_id && v.syntax_.declarations[declaration_ids.at(owner)].kind == kind;
}

auto ValidationEngine::schedule_action(SyntaxId id) -> void {
    const auto& value = v.expressions_[id]; const auto& signature = type(value.type);
    if (background_declaration(value.type, DeclarationKind::job)) return;
    bool valid = signature.name == "Function" && signature.arguments == std::vector<TypeId>{type_id("void")};
    if (signature.name == "Callable" && value.symbol != invalid_id && v.syntax_.expressions[id].kind == SyntaxExpressionKind::name) {
        const auto* callable = &v.symbols_[value.symbol];
        if (callable->kind == ResolvedSymbolKind::declaration && declaration_ids.contains(value.symbol) && v.syntax_.declarations[declaration_ids.at(value.symbol)].kind == DeclarationKind::function)
            callable = &v.symbols_[v.declarations_[declaration_ids.at(value.symbol)].methods.front().symbol];
        valid = callable->kind == ResolvedSymbolKind::callable && callable->parameters.empty() && !callable->asynchronous && callable->type == type_id("void");
    }
    for (auto capture : value.captures) {
        const auto& captured = type(v.symbols_[capture].type);
        if (captured.name == "Scheduler" || captured.name == "ScheduledTask") report(v.syntax_.expressions[id].origin,"Schedule callbacks cannot capture their scheduler or task handle", "GNR2340");
    }
    if (!valid) report(v.syntax_.expressions[id].origin, "Schedules require a job or a synchronous void callback with no parameters", "GNR2340");
}

auto ValidationEngine::lambda(SyntaxId id, std::optional<TypeId> expected) -> TypeId {
    const auto e = v.syntax_.expressions[id]; auto& info = v.expressions_[id];
    const auto previous_narrowed = narrowed;
    const auto previous_catches = std::move(catch_scopes); catch_scopes.clear();
    auto previous_async = async_context; auto previous_return = return_type; auto previous_returns = std::move(returned); const auto previous_loops = loops;
    const auto first_lambda_symbol = v.symbols_.size();
    async_context = false; return_type = invalid_id; returned.clear(); loops = 0; scopes.emplace_back();
    std::unordered_set<SymbolId> captures; capture_sets.push_back(&captures);
    capture_starts.push_back(first_lambda_symbol);
    const auto contextual = expected && type(*expected).name == "Function" ? type(*expected).arguments : std::vector<TypeId>{};
    for (std::size_t i = 0; i < e.parameters.size(); ++i) {
        const auto& parameter = e.parameters[i];
        auto type_id = parameter.type.name.empty() ? (i + 1 < contextual.size() ? contextual[i] : invalid_id) : resolve(parameter.type);
        if (type_id == invalid_id) { report(parameter.origin, "Lambda parameter needs a type or a typed callback context"); type_id = this->type_id("Value"); }
        const auto symbol_id = symbol({ResolvedSymbolKind::parameter, parameter.name, parameter.name, type_id, invalid_id, true}); info.parameters.push_back(symbol_id); bind(parameter.name, symbol_id, parameter.origin);
    }
    statements(e.body);
    auto inferred = returned.empty() ? type_id("void") : returned.front();
    for (std::size_t i = 1; i < returned.size(); ++i) {
        const auto common = common_type(inferred, returned[i]);
        if (!common) {
            report(e.origin, "Lambda returns incompatible types");
            inferred = type_id("Value");
            break;
        }
        inferred = *common;
    }
    if (inferred != type_id("void") && !block_flow(e.body).terminates_path()) report(e.origin, "Lambda may finish without returning a value");
    std::erase_if(captures,[&](auto symbol){ return symbol >= first_lambda_symbol; });
    capture_starts.pop_back();
    info.captures.assign(captures.begin(), captures.end()); std::sort(info.captures.begin(), info.captures.end()); capture_sets.pop_back(); if (!capture_sets.empty()) capture_sets.back()->insert(captures.begin(),captures.end()); scopes.pop_back();
    std::vector<TypeId> signature; for (auto parameter : info.parameters) signature.push_back(v.symbols_[parameter].type); signature.push_back(inferred);
    if (!contextual.empty()) {
        if (signature.size() != contextual.size()) report(e.origin,"Callback parameter count does not match its context");
        else { for (std::size_t i = 0; i + 1 < signature.size(); ++i) if (signature[i] != contextual[i]) report(e.origin,"Callback parameter type does not match its context"); if (type(contextual.back()).name != "Value" && !assignable(contextual.back(),inferred)) report(e.origin,"Callback return type does not match its context"); }
    }
    info.type = intern("Function", "auto", signature);
    narrowed = previous_narrowed;
    catch_scopes = previous_catches;
    async_context = previous_async; return_type = previous_return; returned = std::move(previous_returns); loops = previous_loops;
    return info.type;
}

auto ValidationEngine::validation_definitions(SyntaxId id, bool registry) -> void {
    const auto& value = v.syntax_.expressions[id];
    const auto& actual = type(v.expressions_[id].type);
    if (actual.optional || (actual.name != "Json" && actual.name != "Data" && actual.name != "Value" && actual.name != "Map")) report(value.origin,"Validation definitions require an object of rule strings", "GNR2330");
    if (actual.name == "Map" && (actual.arguments.size() != 2 || actual.arguments[0] != type_id("string") || actual.arguments[1] != type_id("string"))) report(value.origin,"Validation definitions require string keys and values", "GNR2330");
    if (value.kind == SyntaxExpressionKind::literal || value.kind == SyntaxExpressionKind::list) report(value.origin,"Validation definitions require an object", "GNR2330");
    if (value.kind == SyntaxExpressionKind::object) for (std::size_t i = 0; i < value.operands.size(); ++i) {
        const auto& expression = v.syntax_.expressions[value.operands[i]];
        if (!validation::rule_path(value.argument_names[i])) report(value.origin,"Invalid validation field path", "GNR2330");
        if (v.expressions_[value.operands[i]].type != type_id("string")) report(expression.origin,"Validation rule expressions must be strings", "GNR2330");
        if (expression.kind == SyntaxExpressionKind::literal && expression.literal_type == "string") {
            try {
                const auto rules = validation::parse_rule_expression(value.argument_names[i], expression.text);
                if (!registry && std::any_of(rules.begin(),rules.end(),[](const auto& rule) { return rule.name == "custom"; })) report(expression.origin,"Custom validation requires an explicitly passed registry", "GNR2330");
            } catch (const std::logic_error& error) { report(expression.origin,error.what(), "GNR2330"); }
        }
    }
}

auto ValidationEngine::validation_predicate(SyntaxId id) -> void {
    const auto& factory = v.expressions_[id]; const auto& signature = type(factory.type);
    bool valid = signature.name == "Function" && signature.arguments == std::vector<TypeId>{type_id("Json"),type_id("Json"),type_id("bool")};
    if (signature.name == "Callable" && factory.symbol != invalid_id && v.syntax_.expressions[id].kind == SyntaxExpressionKind::name) {
        const auto* callable = &v.symbols_[factory.symbol];
        if (callable->kind == ResolvedSymbolKind::declaration && declaration_ids.contains(factory.symbol)) {
            const auto declaration = declaration_ids.at(factory.symbol);
            if (v.syntax_.declarations[declaration].kind == DeclarationKind::function) callable = &v.symbols_[v.declarations_[declaration].methods.front().symbol];
        }
        valid = callable->kind == ResolvedSymbolKind::callable && callable->parameters == std::vector<TypeId>{type_id("Json"),type_id("Json")} && !callable->asynchronous && callable->type == type_id("bool");
    }
    if (!valid) report(v.syntax_.expressions[id].origin,"Validation predicate must be synchronous, take two Json values and return bool", "GNR2330");
}


} // namespace gungnir::language
