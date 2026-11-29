#include "../internal.hpp"

namespace gungnir::language {

// Resolves and type-checks a call expression: declarations, builtins,
// receiver methods (see call_receiver_method) and user callables.
auto ValidationEngine::call(SyntaxId id, std::optional<TypeId> expected) -> TypeId {
    CallSite site{id, expected, v.syntax_.expressions[id], v.syntax_.expressions[v.syntax_.expressions[id].operands[0]]};
    site.count = site.e.operands.size() - 1;
    v.expressions_[id].argument_order.clear();
    v.expressions_[id].argument_conversions.clear();
    const auto& e = site.e;
    const auto& callee = site.callee;
    auto& info = v.expressions_[site.id];
    auto& callable_id = site.callable_id;
    auto& receiver = site.receiver;
    auto& receiver_expression = site.receiver_expression;
    auto& name = site.name;
    const auto count = site.count;
    auto& argument_types = site.argument_types;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
    if (callee.kind == SyntaxExpressionKind::name) { name = callee.text; callable_id = visible(name, callee.origin, false); }
    else if (callee.kind == SyntaxExpressionKind::member) {
        name = callee.text; receiver_expression = callee.operands[0];
        const auto& prefix = v.syntax_.expressions[receiver_expression];
        if (callee.literal_type == "::" && prefix.kind == SyntaxExpressionKind::name) { callable_id = visible(prefix.text + "::" + name, callee.origin, false); if (callable_id != invalid_id) v.expressions_[receiver_expression] = {type_id("Callable"), builtin(prefix.text,prefix.text,type_id("Callable"))}; }
        if (callable_id == invalid_id) {
            if (callee.literal_type == "::" && prefix.kind == SyntaxExpressionKind::name && (prefix.text == "Route" || prefix.text == "Validator")) {
                receiver = type_id(prefix.text);
                v.expressions_[receiver_expression] = {receiver,visible(prefix.text,prefix.origin)};
            } else receiver = expression(receiver_expression);
            if (type(receiver).optional || callee.literal_type == "?.") report(callee.origin,"Optional method calls require an explicit null guard");
            callable_id = member(unoptional(receiver), name, callee.origin, false);
        }
    } else { report(callee.origin, "Expression is not callable"); }
    if (callable_id != invalid_id && v.symbols_[callable_id].kind == ResolvedSymbolKind::declaration) {
        const auto owner = callable_id; const auto& declaration = v.syntax_.declarations[declaration_ids.at(owner)];
        if (declaration.kind != DeclarationKind::job && std::any_of(declaration.fields.begin(),declaration.fields.end(),[](const auto& field){return field.injection;})) report(e.origin,"Declarations with injected services use the native make(container, ...) factory");
        ResolvedSymbol constructor{ResolvedSymbolKind::callable, declaration.name, v.symbols_[owner].cpp_name, v.symbols_[owner].type, owner};
        for (auto field : v.declarations_[declaration_ids.at(owner)].fields) if (v.symbols_[field].kind == ResolvedSymbolKind::field) { constructor.parameters.push_back(v.symbols_[field].type); constructor.parameter_names.push_back(v.symbols_[field].name); auto original = std::find_if(declaration.fields.begin(),declaration.fields.end(),[&](const auto& f){return f.name == v.symbols_[field].name;}); constructor.defaults.push_back(original == declaration.fields.end() || original->initializer == invalid_id || v.syntax_.expressions[original->initializer].kind != SyntaxExpressionKind::literal ? invalid_id : original->initializer); }
        if (declaration.kind == DeclarationKind::model) { if (count) report(e.origin, "Models use ORM creation rather than data constructors"); constructor.parameters.clear(); constructor.parameter_names.clear(); constructor.defaults.clear(); }
        callable_id = symbol(std::move(constructor));
    }
    if (receiver == invalid_id && callable_id != invalid_id && v.symbols_[callable_id].kind == ResolvedSymbolKind::builtin &&
        (name == "Events" || name == "Queue" || name == "Scheduler" || name == "ScheduledTask"))
        report(e.origin,"Background services cannot be constructed in application source", "GNR2340");
    if (receiver == invalid_id && callable_id != invalid_id && v.symbols_[callable_id].kind == ResolvedSymbolKind::builtin &&
        (name == "Config" || name == "Logger" || name == "Telemetry" || name == "Span"))
        report(e.origin,"Application services and spans cannot be constructed in application source", "GNR2350");
    if (receiver == invalid_id && name == "Error" && callable_id != invalid_id && v.symbols_[callable_id].kind == ResolvedSymbolKind::builtin) {
        arity(1,1); return finish_builtin(type_id("Error"), "gungnir::language::runtime::make_error", {type_id("string")});
    }
    if (receiver == invalid_id && callable_id != invalid_id && v.symbols_[callable_id].kind == ResolvedSymbolKind::builtin && error_type(v.symbols_[callable_id].type)) {
        report(e.origin,"Use Error(\"message\") to create an error or abort(status, message) for HTTP errors", "GNR2380");
        return finish_builtin(v.symbols_[callable_id].type,v.symbols_[callable_id].cpp_name);
    }
    if (callable_id == invalid_id && receiver == invalid_id) {
        if (name == "abort") {
            arity(1,2); const auto result = finish_builtin(type_id("void"), "gungnir::language::runtime::abort_request", {type_id("int"),type_id("string")});
            if (count && v.syntax_.expressions[e.operands[1]].kind == SyntaxExpressionKind::literal) {
                const auto status = integer_constant(e.operands[1]);
                if (status && (*status < 400 || *status > 599)) report(e.origin,"abort requires a status between 400 and 599", "GNR2380");
            }
            return result;
        }
        if (name == "report") {
            arity(2,2); const auto result = finish_builtin(type_id("void"), "gungnir::language::runtime::report_error", {std::nullopt,type_id("Request")});
            if (count && !error_type(argument_types.front())) report(e.origin,"report requires an error value", "GNR2380");
            return result;
        }
        if (name == "noContent") { arity(0,0); return finish_builtin(type_id("Response"), "gungnir::language::runtime::no_content"); }
        if (name == "download") { arity(2,4); return finish_builtin(type_id("Response"), "gungnir::language::runtime::download", {type_id("string"),type_id("string"),type_id("string"),type_id("int")}); }
        if (name == "text" || name == "html" || name == "json" || name == "view" || name == "redirect" || name == "response") {
            arity(1, name == "view" ? 3 : 2);
            const auto result = finish_builtin(type_id("Response"), "gungnir::language::runtime::" + name,
                name == "view" ? std::vector<std::optional<TypeId>>{type_id("string"),type_id("Json"),type_id("int")} : std::vector<std::optional<TypeId>>{name == "json" ? type_id("Json") : type_id("string"),type_id("int")});
            if (name == "view" && count > 1) {
                const auto& data = v.syntax_.expressions[e.operands[2]];
                const auto actual = type(v.expressions_[e.operands[2]].type).name;
                if (data.kind == SyntaxExpressionKind::list || (actual != "Json" && actual != "Data" && actual != "Value")) report(data.origin,"View data must be an object", "GNR2350");
            }
            return result;
        }
        if (name == "exactDecimal") { arity(1,1); return finish_builtin(type_id("Decimal"), "gungnir::model::Decimal", {type_id("string")}); }
        if (name == "authorize") {
            arity(3,3); const auto result = finish_builtin(type_id("void"), "gungnir::language::runtime::authorize", {type_id("Request"),type_id("string"),std::nullopt});
            if (count == 3) {
                const auto resource = v.expressions_[e.operands[3]].type;
                const auto owner = owner_of(resource);
                const bool model = !type(resource).optional && owner != invalid_id && v.syntax_.declarations[declaration_ids.at(owner)].kind == DeclarationKind::model;
                const bool native = !type(resource).optional && std::any_of(options.native_types.begin(), options.native_types.end(), [&](const auto& value) { return value.name == type(resource).name; });
                if (!model && !native) report(v.syntax_.expressions[e.operands[3]].origin,"Authorization requires a model resource or an explicit native resource type", "GNR2350");
            }
            return result;
        }
        if (name == "allow" || name == "deny") { arity(0, name == "allow" ? 0 : 1); return finish_builtin(type_id("Decision"), "gungnir::auth::Decision::" + name, {type_id("string")}); }
    }
    if (receiver != invalid_id && (callable_id == invalid_id || v.symbols_[callable_id].kind == ResolvedSymbolKind::field)) {
        if (auto result = call_receiver_method(site)) {
            return *result;
        }
    }
    if (callable_id != invalid_id && type(v.symbols_[callable_id].type).name == "Next") {
        const auto binding = v.symbols_[callable_id];
        ResolvedSymbol callable{ResolvedSymbolKind::callable,binding.name,binding.cpp_name,type_id("Response"),callable_id,true,true};
        callable.parameters = {type_id("Request")}; callable.parameter_names = {"request"}; callable.defaults = {invalid_id};
        callable_id = symbol(std::move(callable));
    }
    if (callable_id == invalid_id || (v.symbols_[callable_id].kind != ResolvedSymbolKind::callable && v.symbols_[callable_id].kind != ResolvedSymbolKind::builtin && v.symbols_[callable_id].type != type_id("Callable") && type(v.symbols_[callable_id].type).name != "Function")) {
        report(e.origin, "Unknown callable '" + name + "'", "GNR2212"); for (std::size_t i = 1; i < e.operands.size(); ++i) expression(e.operands[i]); info.type = type_id("Value"); return info.type;
    }
    if (callable_id != invalid_id && type(v.symbols_[callable_id].type).name == "Function") {
        const auto binding = v.symbols_[callable_id]; const auto parameters = type(binding.type).arguments;
        ResolvedSymbol callable{ResolvedSymbolKind::callable,binding.name,binding.cpp_name,parameters.back(),callable_id};
        callable.parameters.assign(parameters.begin(),parameters.end()-1);
        for (std::size_t i = 0; i < callable.parameters.size(); ++i) { callable.parameter_names.push_back("argument" + std::to_string(i)); callable.defaults.push_back(invalid_id); }
        callable_id = symbol(std::move(callable));
    }
    const auto signature = v.symbols_[callable_id];
    if (const_model_accessor && callee.kind == SyntaxExpressionKind::name &&
        signature.kind == ResolvedSymbolKind::callable &&
        signature.owner == current_owner && declaration_ids.contains(current_owner) &&
        !appended(v.syntax_.declarations[declaration_ids.at(current_owner)], signature.name))
        report(callee.origin, "Accessors cannot call mutable instance methods", "GNR2208");
    if (callee.kind == SyntaxExpressionKind::member &&
        signature.kind == ResolvedSymbolKind::callable &&
        signature.owner != invalid_id && declaration_ids.contains(signature.owner) &&
        receiver_expression != invalid_id && callee.literal_type != "::") {
        const auto receiver_symbol = v.expressions_[receiver_expression].symbol;
        const bool injection = receiver_symbol != invalid_id &&
            v.symbols_[receiver_symbol].kind == ResolvedSymbolKind::injection;
        const auto& owner_declaration = v.syntax_.declarations[declaration_ids.at(signature.owner)];
        if (!injection && immutable_value(receiver_expression) && !appended(owner_declaration, signature.name))
            report(callee.origin, "Instance methods require a mutable receiver", "GNR2208");
    }
    if (callee.kind == SyntaxExpressionKind::member && callee.literal_type == "::" && signature.kind == ResolvedSymbolKind::callable && signature.owner != invalid_id && declaration_ids.contains(signature.owner) && v.syntax_.declarations[declaration_ids.at(signature.owner)].kind != DeclarationKind::function)
        report(callee.origin,"Instance methods require an instance receiver");
    std::vector<std::size_t> order(signature.parameters.size(), invalid_id);
    bool named = false; std::size_t position = 0;
    for (std::size_t i = 0; i < count; ++i) {
        std::size_t target = position++;
        if (!e.argument_names[i].empty()) { named = true; const auto found = std::find(signature.parameter_names.begin(), signature.parameter_names.end(), e.argument_names[i]); target = static_cast<std::size_t>(found - signature.parameter_names.begin()); }
        else if (named) report(e.origin, "Positional arguments must precede named arguments");
        if (target >= order.size()) { report(e.origin, "Unknown or excessive argument", "GNR2209"); expression(e.operands[i+1]); continue; }
        if (order[target] != invalid_id) report(e.origin, "Argument supplied more than once", "GNR2209");
        order[target] = i; const auto actual = expression(e.operands[i + 1], signature.parameters[target]);
        if (!assignable(signature.parameters[target], actual)) report(v.syntax_.expressions[e.operands[i + 1]].origin, "Call argument type mismatch", "GNR2213");
    }
    for (std::size_t i = 0; i < order.size(); ++i) if (order[i] == invalid_id && (i >= signature.defaults.size() || signature.defaults[i] == invalid_id)) report(e.origin, "Missing required argument '" + signature.parameter_names[i] + "'", "GNR2209");
    info.type = signature.type; info.symbol = callable_id; info.argument_order = std::move(order); info.argument_conversions = signature.parameters;
    v.expressions_[e.operands[0]] = {type_id("Callable"), callable_id};
    if (signature.type == type_id("inferred")) report(e.origin, "Callable result has not been resolved");
    (void)expected; return info.type;
}

// Reports a call whose argument count is outside [low, high].
auto ValidationEngine::call_arity(const CallSite& site, std::size_t low, std::size_t high) -> void {
    const auto& e = site.e;
    const auto& name = site.name;
    const auto count = site.count;
    if (count < low || count > high) report(e.origin, "Incorrect argument count for '" + name + "'", "GNR2209");
}

// Type-checks the arguments of a builtin call against `contexts`, binds the
// call to a builtin symbol emitted as `cpp`, and returns `result`.
auto ValidationEngine::finish_builtin_call(CallSite& site, TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts) -> TypeId {
    const auto& e = site.e;
    auto& info = v.expressions_[site.id];
    auto& callable_id = site.callable_id;
    auto& name = site.name;
    const auto count = site.count;
    auto& argument_types = site.argument_types;
    for (std::size_t i = 0; i < count; ++i) {
        const auto argument = e.operands[i + 1];
        const auto context = i < contexts.size() ? contexts[i] : std::nullopt;
        const auto cached = v.expressions_[argument].type;
        argument_types.push_back(cached != invalid_id && (!context || *context == cached || type(*context).name != "Function")
            ? cached : expression(argument, context));
        if (context && type(*context).name != "Function" && !assignable(*context, argument_types.back()))
            report(e.origin, "Builtin argument type mismatch");
    }
    callable_id = builtin(name, std::move(cpp), result, argument_types);
    info.type = result; info.symbol = callable_id;
    v.expressions_[e.operands[0]] = {type_id("Callable"), callable_id};
    for (std::size_t i = 0; i < count; ++i) { info.argument_order.push_back(i); info.argument_conversions.push_back(i < contexts.size() && contexts[i] && type(*contexts[i]).name != "Function" ? *contexts[i] : argument_types[i]); if (!e.argument_names[i].empty()) report(e.origin, "Named arguments require a declared callable signature"); }
    return result;
}

} // namespace gungnir::language
