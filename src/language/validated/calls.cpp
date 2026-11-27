#include "internal.hpp"

namespace gungnir::language {

auto ValidationEngine::call(SyntaxId id, std::optional<TypeId> expected) -> TypeId {
    const auto e = v.syntax_.expressions[id]; auto& info = v.expressions_[id]; const auto callee = v.syntax_.expressions[e.operands[0]];
    info.argument_order.clear(); info.argument_conversions.clear();
    SymbolId callable_id = invalid_id; TypeId receiver = invalid_id; SyntaxId receiver_expression = invalid_id; std::string name;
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
    const auto count = e.operands.size() - 1;
    std::vector<TypeId> argument_types;
    auto arity = [&](std::size_t low, std::size_t high) { if (count < low || count > high) report(e.origin, "Incorrect argument count for '" + name + "'", "GNR2209"); };
    auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) {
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
    };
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
        const auto t = type(unoptional(receiver));
        if (error_type(unoptional(receiver)) && (name == "message" || name == "status" || name == "type" || name == "errors")) {
            if (callee.literal_type == "::") report(callee.origin,"Error methods require an instance", "GNR2380");
            arity(0,0);
            const auto result = finish_builtin(type_id(name == "errors" ? "Json" : name == "status" ? "int" : "string"), "gungnir::language::runtime::error_" + name);
            v.symbols_[info.symbol].receives_receiver = true;
            return result;
        }
        if (t.name == "Database" && name == "transaction") {
            arity(1,1);
            TypeId result = type_id("void");
            bool valid = false;
            if (count == 1) {
                const auto argument = e.operands[1];
                const auto callback_type = expression(argument);
                const auto signature = type(callback_type);
                if (signature.name == "Function" && signature.arguments.size() == 1) {
                    result = signature.arguments.back();
                    valid = true;
                } else if (signature.name == "Callable" && v.expressions_[argument].symbol != invalid_id && v.syntax_.expressions[argument].kind == SyntaxExpressionKind::name) {
                    auto callback = v.symbols_[v.expressions_[argument].symbol];
                    if (callback.kind == ResolvedSymbolKind::declaration && declaration_ids.contains(v.expressions_[argument].symbol)) {
                        const auto declaration = declaration_ids.at(v.expressions_[argument].symbol);
                        if (v.syntax_.declarations[declaration].kind == DeclarationKind::function)
                            callback = v.symbols_[v.declarations_[declaration].methods.front().symbol];
                    }
                    valid = callback.kind == ResolvedSymbolKind::callable && callback.parameters.empty() && !callback.asynchronous;
                    if (valid) result = callback.type;
                }
            }
            if (!valid) report(e.origin,"Transactions require a synchronous callback with no parameters", "GNR2370");
            return finish_builtin(result,"gungnir::language::runtime::database_transaction");
        }
        if (t.name == "Mail" || t.name == "PendingMail" || t.name == "Notifications") {
            if (callee.literal_type == "::") report(callee.origin,"Delivery service methods require an instance", "GNR2360");
            if ((t.name == "Mail" && name == "to") || (t.name == "PendingMail" && (name == "to" || name == "from" || name == "cc" || name == "bcc" || name == "replyTo"))) {
                arity(1,2); return finish_builtin(type_id("PendingMail"), name, {type_id("string"),type_id("string")});
            }
            if (t.name == "PendingMail" && name == "attach") {
                arity(2,3); return finish_builtin(type_id("PendingMail"), name, {type_id("string"),type_id("string"),type_id("string")});
            }
            if ((t.name == "PendingMail" || t.name == "Notifications") && (name == "send" || name == "queue")) {
                const bool notification = t.name == "Notifications";
                const bool queued = name == "queue";
                const std::size_t source_index = notification ? 1 : 0;
                const std::size_t required = source_index + 1;
                arity(required, queued ? required + 2 : required);
                const auto result = finish_builtin(type_id(queued ? "string" : "void"), name,
                    notification ? std::vector<std::optional<TypeId>>{std::nullopt,std::nullopt,type_id("int"),type_id("bool")} : std::vector<std::optional<TypeId>>{std::nullopt,type_id("int"),type_id("bool")});
                if (count > source_index) {
                    const auto source_type = argument_types[source_index];
                    if (!background_declaration(source_type, notification ? DeclarationKind::notification : DeclarationKind::mail))
                        report(v.syntax_.expressions[e.operands[source_index+1]].origin, notification ? "Delivery requires a non-optional notification" : "Delivery requires a non-optional mail declaration", "GNR2360");
                    else if (notification && count > 0) {
                        const auto owner = owner_of(source_type);
                        const auto declaration_id = declaration_ids.at(owner);
                        const auto& syntax = v.syntax_.declarations[declaration_id];
                        const auto via = std::find_if(syntax.methods.begin(),syntax.methods.end(),[](const auto& method) { return method.name == "via"; });
                        if (via != syntax.methods.end()) {
                            const auto index = static_cast<std::size_t>(via - syntax.methods.begin());
                            const auto& parameters = v.symbols_[v.declarations_[declaration_id].methods[index].symbol].parameters;
                            if (parameters.size() != 1 || argument_types[0] != parameters[0])
                                report(v.syntax_.expressions[e.operands[1]].origin,"Recipient must match the notification's non-optional model type", "GNR2360");
                        }
                    }
                }
                if (queued && count > required) if (auto attempts = integer_constant(e.operands[required+1]); attempts && (*attempts <= 0 || *attempts > std::numeric_limits<unsigned>::max()))
                    report(e.origin,"Delivery attempts are out of range", "GNR2360");
                return result;
            }
        }
        if (t.name == "Config" || t.name == "Logger" || t.name == "Telemetry" || t.name == "Span") {
            if (callee.literal_type == "::") report(callee.origin,"Application service methods require an instance", "GNR2350");
            auto fields = [&](std::size_t index) {
                if (count <= index) return;
                const auto& data = v.syntax_.expressions[e.operands[index + 1]];
                const auto actual = type(v.expressions_[e.operands[index + 1]].type).name;
                if (data.kind == SyntaxExpressionKind::list || (actual != "Json" && actual != "Data" && actual != "Value")) report(data.origin,"Observability attributes must be an object", "GNR2350");
                if (data.kind == SyntaxExpressionKind::object) for (const auto item : data.operands) {
                    const auto value = type(v.expressions_[item].type).name;
                    if (value != "string" && value != "bool" && value != "int" && value != "uint64" && value != "double" && value != "decimal" && value != "null" && value != "Json" && value != "Data" && value != "Value") report(v.syntax_.expressions[item].origin,"Observability attributes require scalar values", "GNR2350");
                    if (v.syntax_.expressions[item].kind == SyntaxExpressionKind::object || v.syntax_.expressions[item].kind == SyntaxExpressionKind::list) report(v.syntax_.expressions[item].origin,"Observability attributes require scalar values", "GNR2350");
                }
            };
            if (t.name == "Config") {
                if (name == "has" || name == "get") { arity(1,1); return finish_builtin(name == "has" ? type_id("bool") : optional(type_id("Json")), name, {type_id("string")}); }
                if (name == "string" || name == "integer" || name == "boolean" || name == "number") {
                    arity(1,2); const auto result = type_id(name == "integer" ? "int" : name == "boolean" ? "bool" : name == "number" ? "double" : "string");
                    return finish_builtin(result, name, {type_id("string"), result});
                }
            }
            if (t.name == "Logger" && (name == "debug" || name == "info" || name == "warning" || name == "error")) {
                arity(1,2); const auto result = finish_builtin(type_id("void"), name, {type_id("string"),type_id("Json")}); fields(1); return result;
            }
            if (t.name == "Telemetry" && (name == "span" || name == "counter" || name == "gauge" || name == "histogram")) {
                arity(name == "gauge" || name == "histogram" ? 2 : 1, name == "span" ? 2 : 3);
                const auto result = finish_builtin(type_id(name == "span" ? "Span" : "void"), name, name == "span" ? std::vector<std::optional<TypeId>>{type_id("string"),type_id("Json")} : std::vector<std::optional<TypeId>>{type_id("string"),type_id("double"),type_id("Json")});
                fields(name == "span" ? 1 : 2);
                if (count && v.syntax_.expressions[e.operands[1]].kind == SyntaxExpressionKind::literal && v.syntax_.expressions[e.operands[1]].text.empty()) report(e.origin,"Telemetry names cannot be empty", "GNR2350");
                if ((name == "counter" || name == "histogram") && count > 1) if (auto value = integer_constant(e.operands[2]); value && *value < 0) report(e.origin,"Telemetry value is out of range", "GNR2350");
                return result;
            }
            if (t.name == "Span") {
                if (name == "valid") { arity(0,0); return finish_builtin(type_id("bool"), name); }
                if (name == "attribute" || name == "error" || name == "end" || name == "traceId" || name == "spanId") {
                    arity(name == "attribute" ? 2 : name == "error" ? 1 : 0, name == "attribute" ? 2 : name == "error" ? 1 : 0);
                    const auto result = finish_builtin(type_id(name == "traceId" || name == "spanId" ? "string" : name == "end" ? "void" : "Span"), "gungnir::observability::" + std::string{name == "traceId" ? "span_trace_id" : name == "spanId" ? "span_id" : "span_" + name}, {type_id("string"),type_id("string")});
                    v.symbols_[info.symbol].receives_receiver = true; return result;
                }
            }
        }
        if (t.name == "Events" || t.name == "Queue" || t.name == "Scheduler" || t.name == "ScheduledTask") {
            if (callee.literal_type == "::") report(callee.origin,"Background service methods require an instance", "GNR2340");
            auto positive = [&](std::size_t index, bool zero = false) {
                if (count <= index) return;
                if (auto value = integer_constant(e.operands[index+1]); value && *value < (zero ? 0 : 1)) report(e.origin,"Background duration and attempt literals are out of range", "GNR2340");
            };
            if (t.name == "Events" && (name == "dispatch" || name == "dispatchAsync")) {
                arity(1,1); const auto result = finish_builtin(type_id("void"), name == "dispatchAsync" ? "dispatch_async" : "dispatch");
                if (count && !background_declaration(argument_types[0], DeclarationKind::event)) report(e.origin,"Dispatch requires a non-optional event", "GNR2340");
                v.symbols_[info.symbol].asynchronous = name == "dispatchAsync"; return result;
            }
            if (t.name == "Queue") {
                if (name == "dispatch" || name == "later") {
                    const bool delayed = name == "later"; arity(delayed ? 2 : 1, delayed ? 4 : 3);
                    const auto result = finish_builtin(type_id("string"),name, delayed ? std::vector<std::optional<TypeId>>{std::nullopt,type_id("int"),type_id("int"),type_id("bool")} : std::vector<std::optional<TypeId>>{std::nullopt,type_id("int"),type_id("bool")});
                    if (count && !background_declaration(argument_types[0], DeclarationKind::job)) report(e.origin,"Queue dispatch requires a non-optional job", "GNR2340");
                    if (delayed) positive(1,true);
                    positive(delayed ? 2 : 1);
                    if (count > (delayed ? 2u : 1u)) if (auto attempts = integer_constant(e.operands[delayed ? 3 : 2]); attempts && *attempts > std::numeric_limits<unsigned>::max()) report(e.origin,"Job attempts exceed the driver range", "GNR2340");
                    return result;
                }
                if (name == "failed") { arity(0,0); return finish_builtin(type_id("Json"),name); }
                if (name == "retry" || name == "forget") { arity(1,1); return finish_builtin(type_id("bool"),name,{type_id("string")}); }
            }
            if (t.name == "Scheduler" && (name == "every" || name == "cron" || name == "hourly" || name == "daily" || name == "weekly" || name == "monthly")) {
                const bool explicit_period = name == "every" || name == "cron"; arity(explicit_period ? 3 : 2, explicit_period ? 3 : 2);
                const auto callback = intern("Function","auto",{type_id("void")});
                const auto result = finish_builtin(type_id("ScheduledTask"), name, explicit_period ? std::vector<std::optional<TypeId>>{type_id("string"),type_id(name == "every" ? "int" : "string"),callback} : std::vector<std::optional<TypeId>>{type_id("string"),callback});
                if (count == (explicit_period ? 3u : 2u)) schedule_action(e.operands.back());
                if (name == "every") positive(1);
                if (count) { const auto& label = v.syntax_.expressions[e.operands[1]]; if (label.kind == SyntaxExpressionKind::literal && label.literal_type == "string" && label.text.empty()) report(label.origin,"Scheduled task name must not be empty", "GNR2340"); }
                if (name == "cron" && count >= 2) { const auto& cron = v.syntax_.expressions[e.operands[2]]; if (cron.kind == SyntaxExpressionKind::literal && cron.literal_type == "string") try { scheduler::CronExpression checked{cron.text}; } catch (const std::exception& error) { report(cron.origin,error.what(),"GNR2340"); } }
                return result;
            }
            if (t.name == "ScheduledTask") {
                if (name == "timezone") { arity(1,1); return finish_builtin(type_id("ScheduledTask"),name,{type_id("string")}); }
                if (name == "withoutOverlapping" || name == "onOneServer") { arity(0,1); positive(0); return finish_builtin(type_id("ScheduledTask"),name,{type_id("int")}); }
            }
        }
        if (t.name == "Validator") {
            const auto& prefix = v.syntax_.expressions[receiver_expression];
            const bool static_api = callee.literal_type == "::" && prefix.kind == SyntaxExpressionKind::name && prefix.text == "Validator";
            if (callee.literal_type == "::" && !static_api) report(callee.origin,"Static validation calls use Validator", "GNR2330");
            if (name == "make") {
                if (!static_api) report(callee.origin,"Construct a registry with Validator::make()", "GNR2330");
                arity(0,0); return finish_builtin(type_id("Validator"), "gungnir::validation::Engine::make");
            }
            if (name == "extend") {
                if (static_api) report(callee.origin,"Custom validation rules require a registry instance", "GNR2330");
                arity(3,3);
                const auto result = finish_builtin(type_id("void"), name, {type_id("string"),type_id("string"),intern("Function","auto",{type_id("Json"),type_id("Json"),type_id("bool")})});
                if (count == 3) validation_predicate(e.operands[3]);
                if (count >= 1) { const auto& argument = v.syntax_.expressions[e.operands[1]]; if (argument.kind == SyntaxExpressionKind::literal && argument.literal_type == "string" && !validation::rule_identifier(argument.text)) report(argument.origin,"Invalid custom validation rule name", "GNR2330"); }
                return result;
            }
            if (name == "validate" || name == "check") {
                arity(2,2);
                const auto result = finish_builtin(type_id(name == "validate" ? "Json" : "ValidationResult"), "gungnir::language::runtime::" + name + "_data", {type_id("Json"),type_id("Json")});
                v.symbols_[info.symbol].receives_receiver = !static_api;
                if (count >= 2) validation_definitions(e.operands[2], !static_api);
                return result;
            }
        }
        if (t.name == "ValidationResult") {
            if (callee.literal_type == "::") report(callee.origin,"Validation results require an instance", "GNR2330");
            if (name == "valid" || name == "failed") { arity(0,0); return finish_builtin(type_id("bool"), name); }
            if (name == "values") { arity(0,0); return finish_builtin(type_id("Json"), name); }
            if (name == "errors") { arity(0,0); return finish_builtin(intern("Map","std::unordered_map<gungnir::String,std::vector<gungnir::String>>",{type_id("string"),sequence("List",type_id("string"))}), name); }
        }
        if (t.name == "UploadedFile") {
            if (callee.literal_type == "::") report(callee.origin,"Upload methods require an instance", "GNR2330");
            if (name == "field" || name == "name" || name == "contentType" || name == "bytes") { arity(0,0); return finish_builtin(type_id("string"), name == "name" ? "original_name" : name == "contentType" ? "media_type" : name); }
            if (name == "size") { arity(0,0); return finish_builtin(type_id("uint64"), name); }
        }
        if (t.name == "Route") {
            if (callee.literal_type != "::") report(callee.origin,"Route helpers require static calls", "GNR2320");
            if (name == "has") { arity(1,1); return finish_builtin(type_id("bool"), "gungnir::language::runtime::route_has", {type_id("string")}); }
            if (name == "url") {
                arity(1,2);
                const auto result = finish_builtin(type_id("string"), "gungnir::language::runtime::route_url", {type_id("string"),type_id("Json")});
                if (count == 2) {
                    const auto& params = v.syntax_.expressions[e.operands[2]];
                    const auto& container = type(v.expressions_[e.operands[2]].type);
                    if (container.optional || (container.name != "Json" && container.name != "Data" && container.name != "Map"))
                        report(params.origin,"URL parameters require an object", "GNR2320");
                    if (container.name == "Map" && !container.arguments.empty()) {
                        const auto value = container.arguments.back(); const auto& item = type(value);
                        if (item.optional || (item.name != "string" && !numeric(value) && item.name != "bool"))
                            report(params.origin,"URL parameters require scalar values", "GNR2320");
                    }
                    if (params.kind == SyntaxExpressionKind::object) for (auto value : params.operands) {
                        const auto& item = type(v.expressions_[value].type);
                        if (item.optional || (item.name != "string" && !numeric(v.expressions_[value].type) && item.name != "bool"))
                            report(v.syntax_.expressions[value].origin,"URL parameters require scalar values", "GNR2320");
                    }
                }
                return result;
            }
            report(callee.origin,"Route declarations belong at module scope", "GNR2320");
            return finish_builtin(type_id("void"), "gungnir::Route::" + name);
        }
        if (t.name == "CacheLock") {
            if (callee.literal_type == "::") report(callee.origin,"Lock methods require an instance");
            if (name == "acquire" || name == "release") { arity(0,0); return finish_builtin(type_id("bool"), name); }
            if (name == "renew") { arity(0,1); return finish_builtin(type_id("bool"), name, {type_id("int")}); }
        }
        if (t.name == "Cache" || t.name == "Storage" || t.name == "StorageDisk") {
            if (callee.literal_type == "::") report(callee.origin,"Service methods require an instance");
            if (t.name == "Cache") {
                if (name == "get" || name == "has" || name == "forget") {
                    arity(1,1); return finish_builtin(name == "get" ? optional(type_id("Json")) : type_id("bool"), name, {type_id("string")});
                }
                if (name == "put") { arity(2,3); return finish_builtin(type_id("void"), name, {type_id("string"),type_id("Json"),type_id("int")}); }
                if (name == "lock") { arity(2,2); return finish_builtin(type_id("CacheLock"), name, {type_id("string"),type_id("int")}); }
                if (name == "flush") { arity(0,0); return finish_builtin(type_id("void"), name); }
                if (name == "remember" || name == "rememberLocked") {
                    const auto factory_index = name == "remember" ? 3U : 4U;
                    arity(factory_index,factory_index);
                    const auto callback = intern("Function","auto",{type_id("Json")});
                    const auto result = name == "remember"
                        ? finish_builtin(type_id("Json"), name, {type_id("string"),type_id("int"),callback})
                        : finish_builtin(type_id("Json"), name, {type_id("string"),type_id("int"),type_id("int"),callback});
                    if (count == factory_index) {
                        const auto& factory = v.expressions_[e.operands[factory_index]];
                        const auto& signature = type(factory.type);
                        bool valid = signature.name == "Function" && signature.arguments.size() == 1 && assignable(type_id("Json"),signature.arguments.back());
                        if (signature.name == "Callable" && factory.symbol != invalid_id && v.syntax_.expressions[e.operands[factory_index]].kind == SyntaxExpressionKind::name) {
                            const auto* callable = &v.symbols_[factory.symbol];
                            if (callable->kind == ResolvedSymbolKind::declaration && declaration_ids.contains(factory.symbol)) {
                                const auto declaration = declaration_ids.at(factory.symbol);
                                if (v.syntax_.declarations[declaration].kind == DeclarationKind::function)
                                    callable = &v.symbols_[v.declarations_[declaration].methods.front().symbol];
                            }
                            valid = callable->kind == ResolvedSymbolKind::callable && callable->parameters.empty() && !callable->asynchronous && assignable(type_id("Json"),callable->type);
                        }
                        if (!valid) report(v.syntax_.expressions[e.operands[factory_index]].origin,"Cache factory must be a synchronous callable with no parameters and a JSON-compatible result");
                    }
                    return result;
                }
            } else {
                if (t.name == "Storage" && name == "disk") { arity(0,1); return finish_builtin(type_id("StorageDisk"), name, {type_id("string")}); }
                if (name == "get" || name == "exists" || name == "remove" || name == "size") {
                    arity(1,1); return finish_builtin(name == "get" ? optional(type_id("string")) : type_id(name == "size" ? "uint64" : "bool"), name, {type_id("string")});
                }
                if (name == "put" || name == "copy" || name == "move") { arity(2,2); return finish_builtin(type_id(name == "put" ? "void" : "bool"), name, {type_id("string"),type_id("string")}); }
                if (name == "files") { arity(0,1); return finish_builtin(sequence("List",type_id("string")), name, {type_id("string")}); }
            }
        }
        if (t.name == "Authentication") {
            if (name == "attempt") {
                arity(2,3);
                const auto result = finish_builtin(type_id("bool"), "gungnir::language::runtime::auth_attempt",
                    {type_id("Request"),type_id("Json"),type_id("bool")});
                if (count >= 2) {
                    const auto& credentials = v.syntax_.expressions[e.operands[2]];
                    const auto actual = type(v.expressions_[e.operands[2]].type).name;
                    if (actual != "Json" && actual != "Data" && actual != "Value") report(credentials.origin,"Credentials must be an object");
                    if (credentials.kind == SyntaxExpressionKind::object) {
                        for (const auto& key : {"email","password"}) {
                            const auto item = std::find(credentials.argument_names.begin(),credentials.argument_names.end(),key);
                            if (item == credentials.argument_names.end()) report(credentials.origin,"Credentials require email and password strings");
                            else if (v.expressions_[credentials.operands[static_cast<std::size_t>(item-credentials.argument_names.begin())]].type != type_id("string")) report(credentials.origin,"Credential values must be strings");
                        }
                    }
                }
                return result;
            }
            if (name == "logout") { arity(1,1); return finish_builtin(type_id("void"),"gungnir::language::runtime::auth_logout",{type_id("Request")}); }
        }
        if (t.name == "Password") {
            if (name == "hash" || name == "verify" || name == "needsRehash") {
                if (callee.literal_type != "::") report(callee.origin,"Password APIs use static calls");
                arity(name == "verify" ? 2 : 1,name == "verify" ? 2 : 1);
                return finish_builtin(type_id(name == "hash" ? "string" : "bool"), "gungnir::language::runtime::password_" + snake(name), {type_id("string"),type_id("string")});
            }
        }
        for (const auto& binding : options.native_callables) if (binding.owner == t.name && binding.name == name) {
            ResolvedSymbol callable{ResolvedSymbolKind::builtin, name, binding.cpp_name, resolve({binding.result}), owner_of(receiver), true, binding.asynchronous};
            for (const auto& parameter : binding.parameters) { callable.parameters.push_back(resolve({parameter.type})); callable.parameter_names.push_back(parameter.name); callable.defaults.push_back(parameter.optional ? invalid_id - 1 : invalid_id); }
            callable_id = symbol(std::move(callable)); break;
        }
        if (callable_id == invalid_id && t.name == "Table") {
            if (name == "create" || name == "alter") { arity(2, 2); return finish_builtin(type_id("void"), name, {type_id("string"), intern("Function", "auto", {type_id("Column"), type_id("void")})}); }
            if (name == "drop" || name == "dropIfExists" || name == "rename") { arity(name == "rename" ? 2 : 1, name == "rename" ? 2 : 1); return finish_builtin(type_id("void"), snake(name)); }
        }
        if (callable_id == invalid_id && t.name == "Column") {
            static const std::unordered_set<std::string> columns{"id","string","text","integer","tinyInteger","smallInteger","mediumInteger","bigInteger","boolean","decimal","float","double","json","uuid","date","time","datetime","timestamp","timestampTz","binary","foreignId","softDeletes"};
            static const std::unordered_set<std::string> commands{"timestamps","timestampsTz","dropTimestamps","dropSoftDeletes","drop","rename","dropColumn","dropIndex","dropForeign","dropUnique","renameIndex"};
            if (columns.contains(name)) { arity(name == "id" || name == "softDeletes" ? 0 : 1, name == "decimal" ? 3 : name == "string" ? 2 : 1); return finish_builtin(type_id("ColumnDefinition"), name == "datetime" ? "date_time" : name == "float" ? "floating" : name == "double" ? "double_precision" : snake(name)); }
            if (commands.contains(name)) { arity(name.starts_with("timestamps") || name == "dropTimestamps" ? 0 : 1, name == "rename" || name == "renameIndex" ? 2 : 1); return finish_builtin(type_id("void"), name == "dropColumn" ? "drop" : snake(name)); }
            if (name == "index" || name == "unique" || name == "primary" || name == "foreign") { arity(1, 2); return finish_builtin(type_id(name == "foreign" ? "ForeignKeyDefinition" : "IndexDefinition"), name); }
        }
        if (callable_id == invalid_id && (t.name == "ColumnDefinition" || t.name == "IndexDefinition" || t.name == "ForeignKeyDefinition")) {
            static const std::unordered_set<std::string> modifiers{"nullable","defaultValue","unique","index","primary","unsigned","references","on","onDelete","onUpdate","cascadeOnDelete","cascadeOnUpdate","restrictOnDelete","nullOnDelete"};
            if (modifiers.contains(name)) { arity(0, 1); return finish_builtin(unoptional(receiver), snake(name)); }
        }
        if (callable_id == invalid_id && t.name == "Decimal" && (name == "string" || name == "toDouble")) { arity(0,0); return finish_builtin(type_id(name == "string" ? "string" : "double"), name == "string" ? "string" : "to_double"); }
        if (callable_id == invalid_id && t.name == "Request") {
            if (name == "session") { arity(0,0); return finish_builtin(type_id("Session"), "shared_session"); }
            if (name == "user") { arity(0,0); return finish_builtin(optional(type_id("AuthIdentity")), "current_user"); }
            if (name == "structuredInput") { arity(0,0); return finish_builtin(type_id("Json"), "structured_input"); }
            if (name == "json") { arity(0,0); return finish_builtin(type_id("Json"), name); }
            if (name == "validate" || name == "check") {
                arity(1,2);
                const auto result = finish_builtin(type_id(name == "validate" ? "Json" : "ValidationResult"), "gungnir::language::runtime::" + name, {type_id("Json"),type_id("Validator")});
                v.symbols_[info.symbol].receives_receiver = true;
                if (count) validation_definitions(e.operands[1], count == 2);
                return result;
            }
            if (name == "file" || name == "hasFile") { arity(1,1); return finish_builtin(name == "file" ? optional(type_id("UploadedFile")) : type_id("bool"), name == "hasFile" ? "has_file" : name, {type_id("string")}); }
            if (name == "files") { arity(0,1); return finish_builtin(sequence("List",type_id("UploadedFile")), name, {type_id("string")}); }
            const auto input_map = intern("Map", "std::unordered_map<gungnir::String,gungnir::String>", {type_id("string"),type_id("string")});
            if (name == "query") { arity(0,1); return finish_builtin(count ? type_id("string") : input_map, name, {type_id("string")}); }
            if (name == "all" || name == "headers" || name == "parameters" || name == "cookies" || name == "form") { arity(0,0); return finish_builtin(input_map, name); }
            if (name == "only" || name == "except") { arity(1,1); return finish_builtin(input_map, name, {sequence("List",type_id("string"))}); }
            if (name == "method") { arity(0,0); return finish_builtin(type_id("string"), "method_name"); }
            static const std::unordered_set<std::string> keyed_strings{"header","parameter","input","cookie"};
            if (keyed_strings.contains(name)) { arity(1,1); return finish_builtin(type_id("string"), name, {type_id("string")}); }
            static const std::unordered_set<std::string> strings{"body","path","target","contentType","userAgent","host","authorization","bearerToken","clientIp"};
            if (strings.contains(name)) { arity(0,0); return finish_builtin(type_id("string"), snake(name)); }
            static const std::unordered_set<std::string> states{"cancelled","secure","hasServices","hasSession","hasAuth","authenticated","guest","expectsJson","isJson"};
            if (states.contains(name)) { arity(0,0); return finish_builtin(type_id("bool"), snake(name)); }
            if (name == "has" || name == "hasParameter" || name == "accepts") { arity(1,1); return finish_builtin(type_id("bool"), snake(name), {type_id("string")}); }
        }
        if (callable_id == invalid_id && t.name == "Response") {
            const bool mutation = (name == "header" && count == 2) ||
                ((name == "status" || name == "body") && count == 1);
            if (mutation && receiver_expression != invalid_id) {
                const auto kind = v.syntax_.expressions[receiver_expression].kind;
                if (kind == SyntaxExpressionKind::name || kind == SyntaxExpressionKind::member ||
                    kind == SyntaxExpressionKind::subscript) writable(receiver_expression);
            }
            if (name == "header") { arity(1,2); return finish_builtin(type_id(count == 1 ? "string" : "Response"), name, {type_id("string"),type_id("string")}); }
            if (name == "status") { arity(0,1); return finish_builtin(type_id(count ? "Response" : "int"), name, {type_id("int")}); }
            if (name == "body") { arity(0,1); return finish_builtin(type_id(count ? "Response" : "string"), name, {type_id("string")}); }
            if (name == "headers") { arity(0,0); return finish_builtin(intern("Map", "std::unordered_map<gungnir::String,gungnir::String>", {type_id("string"),type_id("string")}), name); }
        }
        if (callable_id == invalid_id && (t.name == "Json" || t.name == "Value" || t.name == "Data")) {
            if (name == "string" || name == "dump") { arity(0,0); return finish_builtin(type_id("string"), name); }
            if (name == "get") { arity(1,1); return finish_builtin(optional(type_id("Json")), "find", {type_id("string")}); }
            if (name == "asArray") { arity(0,0); return finish_builtin(sequence("List",type_id("Json")), "as_array"); }
            if (name == "asObject") { arity(0,0); return finish_builtin(intern("Map", "std::unordered_map<gungnir::String,gungnir::Json>", {type_id("string"),type_id("Json")}), "as_object"); }
            static const std::unordered_set<std::string> states{"isNull","isBoolean","isInteger","isNumber","isString","isArray","isObject"};
            if (states.contains(name)) { arity(0,0); return finish_builtin(type_id("bool"), snake(name)); }
        }
        if (callable_id == invalid_id && t.name == "Session") {
            if (name == "id") { arity(0,0); return finish_builtin(type_id("string"), name); }
            if (name == "get" || name == "flashed" || name == "has") { arity(1,1); return finish_builtin(type_id(name == "has" ? "bool" : "string"), name, {type_id("string")}); }
            if (name == "put" || name == "flash") { arity(2,2); return finish_builtin(type_id("void"), name, {type_id("string"),type_id("string")}); }
            if (name == "forget") { arity(1,1); return finish_builtin(type_id("void"), name, {type_id("string")}); }
            if (name == "clear" || name == "invalidate" || name == "regenerate") { arity(0,0); return finish_builtin(type_id("void"), name); }
            if (name == "regenerated") { arity(0,0); return finish_builtin(type_id("bool"), name); }
            if (name == "values") { arity(0,0); return finish_builtin(intern("Map", "std::unordered_map<gungnir::String,gungnir::String>", {type_id("string"),type_id("string")}), name); }
        }
        if (callable_id == invalid_id && t.name == "AuthIdentity" && name == "role") { arity(1,1); return finish_builtin(type_id("bool"), name, {type_id("string")}); }
        if (callable_id == invalid_id && t.name == "Response" && (name == "cookie" || name == "withoutCookie")) {
            arity(name == "cookie" ? 2 : 1, 3);
            if (receiver_expression != invalid_id) {
                const auto kind = v.syntax_.expressions[receiver_expression].kind;
                if (kind == SyntaxExpressionKind::name || kind == SyntaxExpressionKind::member || kind == SyntaxExpressionKind::subscript)
                    writable(receiver_expression);
            }
            const auto result = finish_builtin(type_id("Response"), "gungnir::language::runtime::response_" + snake(name), name == "cookie"
                ? std::vector<std::optional<TypeId>>{type_id("string"),type_id("string"),type_id("Json")}
                : std::vector<std::optional<TypeId>>{type_id("string"),type_id("string"),type_id("Json")});
            if (count == 3) {
                const auto& cookie_options = v.syntax_.expressions[e.operands[3]];
                const auto option_type = type(v.expressions_[e.operands[3]].type).name;
                if (option_type != "Json" && option_type != "Data" && option_type != "Value") report(cookie_options.origin, "Cookie options must be an object");
                if (cookie_options.kind == SyntaxExpressionKind::object) for (std::size_t i = 0; i < cookie_options.operands.size(); ++i) {
                    const auto& key = cookie_options.argument_names[i];
                    const auto actual = v.expressions_[cookie_options.operands[i]].type;
                    const auto expected_type = key == "secure" || key == "httpOnly" ? type_id("bool") : key == "maxAge" ? type_id("int") : type_id("string");
                    if (key != "path" && key != "domain" && key != "maxAge" && key != "secure" && key != "httpOnly" && key != "sameSite") report(cookie_options.origin, "Unknown cookie option '" + key + "'");
                    else if (!assignable(expected_type, actual) && !(key == "domain" && type(actual).name == "null")) report(cookie_options.origin, "Cookie option type mismatch");
                }
            }
            v.symbols_[info.symbol].receives_receiver = true;
            return result;
        }
        const auto owner = owner_of(receiver);
        const bool model = owner != invalid_id && v.syntax_.declarations[declaration_ids.at(owner)].kind == DeclarationKind::model;
        if (model && callable_id != invalid_id) {
            const auto& relations = v.declarations_[declaration_ids.at(owner)].relationships;
            const auto found = std::find_if(relations.begin(), relations.end(),
                [&](const auto& relation) { return relation.field == callable_id; });
            if (found != relations.end()) {
                arity(0, 0);
                if (callee.literal_type == "::") report(callee.origin, "Relationship queries require an instance receiver", "GNR2311");
                const auto cpp = "gungnir::language::runtime::relationship_query<&" +
                    type(unoptional(receiver)).cpp_name + "::" + name + ">";
                const auto result = finish_builtin(sequence("Query", found->related), cpp);
                v.symbols_[info.symbol].receives_receiver = true;
                v.symbols_[info.symbol].owner = found->field;
                return result;
            }
        }
        const bool relation_type = t.name == "HasOne" || t.name == "HasMany" ||
            t.name == "BelongsTo" || t.name == "BelongsToMany" ||
            t.name == "HasOneThrough" || t.name == "HasManyThrough";
        if (callable_id == invalid_id && relation_type) {
            const auto related = t.arguments[0];
            const bool many = t.name == "HasMany" || t.name == "BelongsToMany" || t.name == "HasManyThrough";
            if (name == "loaded" || name == "empty") { arity(0, 0); return finish_builtin(type_id("bool"), name); }
            if (name == "unload") {
                arity(0, 0);
                if (immutable_value(receiver_expression))
                    report(callee.origin, "Cannot modify an immutable binding", "GNR2208");
                return finish_builtin(type_id("void"), name);
            }
            if (name == "get") { arity(0, 0); return finish_builtin(many ? sequence("List", related) : related, name); }
            if (many && (name == "size" || name == "count")) { arity(0, 0); return finish_builtin(type_id("int"), "size"); }
            if (!many && name == "value") {
                arity(0, 0);
                const auto result = finish_builtin(optional(related), "gungnir::language::runtime::relationship_value");
                v.symbols_[info.symbol].receives_receiver = true;
                return result;
            }
            if (t.name == "BelongsToMany" && (name == "attach" || name == "detach")) {
                arity(name == "attach" ? 1 : 0, 1);
                const auto& field = v.syntax_.expressions[receiver_expression];
                if (field.kind != SyntaxExpressionKind::member || field.operands.empty()) {
                    report(e.origin, "Pivot mutations require a model relationship access", "GNR2311");
                    return finish_builtin(type_id("int"), name);
                }
                const auto parent = v.expressions_[field.operands[0]].type;
                if (immutable_value(field.operands[0]))
                    report(e.origin, "Cannot modify an immutable binding", "GNR2208");
                const auto parent_declaration = declaration_ids.at(owner_of(parent));
                const auto& relations = v.declarations_[parent_declaration].relationships;
                const auto relation = std::find_if(relations.begin(), relations.end(), [&](const auto& value) {
                    return value.field == v.expressions_[receiver_expression].symbol;
                });
                const auto related_declaration = declaration_ids.at(owner_of(related));
                const auto key = relationship_key_type(related_declaration,
                    relation == relations.end() ? primary_key(related_declaration) : relation->keys[4], e.origin);
                const bool list = count && (v.syntax_.expressions[e.operands[1]].kind == SyntaxExpressionKind::list ||
                    type(expression(e.operands[1])).name == "List");
                const auto result = finish_builtin(type_id("int"), "gungnir::language::runtime::relationship_" + name +
                    "<&" + type(unoptional(parent)).cpp_name + "::" + field.text + ">",
                    list
                        ? std::vector<std::optional<TypeId>>{sequence("List", key)}
                        : std::vector<std::optional<TypeId>>{key});
                v.symbols_[info.symbol].receives_receiver = true;
                info.receiver_expression = field.operands[0];
                return result;
            }
        }
        if (callable_id == invalid_id && (model || t.name == "Query")) {
            const auto model_type = model ? unoptional(receiver) : t.arguments[0];
            const auto model_declaration = declaration_ids.at(owner_of(model_type));
            const auto query_type = sequence("Query", model_type);
            const auto query_cpp = [&](const std::string& method) { return model ? "query()." + method : method; };
            const auto scalar_argument = [&](std::size_t index) {
                if (index >= count) return;
                const auto value = unoptional(expression(e.operands[index + 1]));
                const auto& value_name = type(value).name;
                if (!numeric(value) && value_name != "Decimal" && value_name != "string" &&
                    value_name != "bool" && value_name != "null")
                    report(e.origin, "ORM values require scalar or optional scalar attributes", "GNR2311");
            };
            if (name == "all" || name == "get") {
                arity(0, 0); return finish_builtin(sequence("Collection", model_type), query_cpp("get"));
            }
            if (name == "first" || name == "firstOrFail") {
                arity(0, 0); return finish_builtin(name == "first" ? optional(model_type) : model_type, query_cpp(snake(name)));
            }
            if (name == "find" || name == "findOrFail") {
                arity(1, 1);
                const auto key = relationship_key_type(model_declaration, primary_key(model_declaration), e.origin);
                const auto result = finish_builtin(name == "find" ? optional(model_type) : model_type,
                    model ? snake(name) : "gungnir::language::runtime::query_" + snake(name), {key});
                if (!model) v.symbols_[info.symbol].receives_receiver = true;
                return result;
            }
            if (model && (name == "fresh" || name == "replicate")) {
                arity(0,0);
                if (callee.literal_type == "::") report(callee.origin,"Model state methods require an instance receiver", "GNR2311");
                return finish_builtin(name == "fresh" ? optional(model_type) : model_type,name);
            }
            if (model && (name == "firstOrCreate" || name == "updateOrCreate")) {
                arity(name == "firstOrCreate" ? 1 : 2,2);
                if (const_model_accessor) report(callee.origin,"Accessors cannot persist models", "GNR2308");
                return finish_builtin(model_type,snake(name),{type_id("Json"),type_id("Json")});
            }
            if (model && name == "createMany") {
                arity(1,1);
                if (const_model_accessor) report(callee.origin,"Accessors cannot persist models", "GNR2308");
                return finish_builtin(sequence("Collection",model_type),"create_many",{sequence("List",type_id("Json"))});
            }
            if (model && name == "findMany") {
                arity(1,1);
                const auto key = relationship_key_type(model_declaration,primary_key(model_declaration),e.origin);
                return finish_builtin(sequence("Collection",model_type),"find_many",{sequence("List",key)});
            }
            if (model && (name == "fill" || name == "forceFill")) {
                arity(1,1);
                if (callee.literal_type == "::" || const_model_accessor || immutable_value(receiver_expression)) report(callee.origin,"Mass assignment requires a mutable model instance", "GNR2208");
                return finish_builtin(model_type,snake(name),{type_id("Json")});
            }
            if (!model && name == "withoutEagerLoads") { arity(0,0); return finish_builtin(query_type,"without_eager_loads"); }
            if (model && name == "relationCount") { arity(1,1); return finish_builtin(type_id("int"),"relation_count",{type_id("string")}); }
            if (model && name == "create") { if (const_model_accessor) report(callee.origin,"Accessors cannot persist models", "GNR2308"); arity(1, 1); return finish_builtin(model_type, name, {type_id("Json")}); }
            if (name == "count" || (!model && name == "exists")) {
                arity(0, 0); return finish_builtin(type_id(name == "exists" ? "bool" : "int"), query_cpp(name));
            }
            if (name == "paginate") {
                arity(0, 2); return finish_builtin(sequence("Page", model_type), query_cpp(name), {type_id("int"), type_id("int")});
            }
            static const std::unordered_set<std::string> mutations{"save", "remove", "forceRemove", "update", "restore", "touch", "refresh"};
            if (const_model_accessor && mutations.contains(name)) report(callee.origin,"Accessors cannot persist models", "GNR2308");
            if (mutations.contains(name) && (model || (name != "save" && name != "touch" && name != "refresh"))) {
                arity(name == "update" ? 1 : 0, name == "update" ? 1 : 0);
                if (model && callee.literal_type == "::") report(callee.origin, "Model mutations require an instance receiver", "GNR2311");
                if (model && immutable_value(receiver_expression))
                    report(callee.origin, "Cannot modify an immutable binding", "GNR2208");
                return finish_builtin(type_id(model ? "bool" : "int"), snake(name), {type_id("Json")});
            }
            if (model && (name == "dirty" || name == "exists" || name == "trashed" || name == "relationLoaded" || name == "isDirty")) {
                if (callee.literal_type == "::") report(callee.origin, "Model state methods require an instance receiver", "GNR2311");
                const bool argument = name == "relationLoaded" || name == "isDirty";
                arity(argument ? 1 : 0, argument ? 1 : 0);
                return finish_builtin(type_id("bool"), snake(name), {type_id("string")});
            }
            if (model && name == "unloadRelations") {
                arity(0, 0);
                if (immutable_value(receiver_expression))
                    report(callee.origin, "Cannot modify an immutable binding", "GNR2208");
                return finish_builtin(type_id("void"), "unload_relations");
            }
            if (name == "query") { arity(0, 0); if (model) return finish_builtin(query_type, name); }
            if (name == "where" || name == "orWhere") {
                arity(2, 3); scalar_argument(count == 3 ? 2 : 1);
                if (count == 3) {
                    const auto& comparison = v.syntax_.expressions[e.operands[2]];
                    static const std::unordered_set<std::string> comparisons{"=", "==", "!=", "<>", "<", "<=", ">", ">=", "like"};
                    if (comparison.literal_type == "string" && !comparisons.contains(comparison.text))
                        report(comparison.origin, "Unsupported ORM comparison", "GNR2311");
                }
                return finish_builtin(query_type, query_cpp(snake(name)), count == 3
                    ? std::vector<std::optional<TypeId>>{type_id("string"), type_id("string"), std::nullopt}
                    : std::vector<std::optional<TypeId>>{type_id("string"), std::nullopt});
            }
            if (name == "whereIn" || name == "whereNotIn") {
                arity(2, 2);
                if (count > 1) {
                    const auto& argument = v.syntax_.expressions[e.operands[2]];
                    const auto values = expression(e.operands[2], argument.kind == SyntaxExpressionKind::list && argument.operands.empty()
                        ? std::optional<TypeId>{sequence("List", type_id("int"))} : std::nullopt);
                    if (type(values).name != "List" || type(values).arguments.empty()) report(e.origin, "whereIn requires a list of scalar attributes", "GNR2311");
                    else {
                        const auto element = unoptional(type(values).arguments[0]);
                        const auto& element_name = type(element).name;
                        if (!numeric(element) && element_name != "string" && element_name != "bool" && element_name != "Decimal" && element_name != "null")
                            report(e.origin, "whereIn requires a list of scalar attributes", "GNR2311");
                    }
                }
                return finish_builtin(query_type, query_cpp(snake(name)), {type_id("string"), std::nullopt});
            }
            if (name == "orderBy" || name == "orderByDesc" || name == "latest" || name == "oldest") {
                arity(name == "latest" || name == "oldest" ? 0 : 1, name == "orderBy" ? 2 : 1);
                if (name == "orderBy" && count == 2) {
                    const auto& direction = v.syntax_.expressions[e.operands[2]];
                    if (direction.literal_type == "string" && direction.text != "asc" && direction.text != "desc")
                        report(direction.origin, "Order direction must be asc or desc", "GNR2311");
                }
                return finish_builtin(query_type, query_cpp(snake(name)), {type_id("string"), type_id("string")});
            }
            if (name == "limit" || name == "offset" || name == "take" || name == "skip") {
                arity(1, 1); return finish_builtin(query_type, query_cpp(name), {type_id("int")});
            }
            if (name == "with" || name == "withCount") {
                arity(1, 1);
                const bool list = count && (v.syntax_.expressions[e.operands[1]].kind == SyntaxExpressionKind::list ||
                    type(expression(e.operands[1])).name == "List");
                return finish_builtin(query_type, query_cpp(snake(name)), {list
                    ? sequence("List", type_id("string")) : type_id("string")});
            }
            if (name == "select") { arity(1, 1); return finish_builtin(query_type, query_cpp(name), {sequence("List", type_id("string"))}); }
            if (name == "withDeleted" || name == "onlyDeleted") { arity(0, 0); return finish_builtin(query_type, query_cpp(snake(name))); }
        }
        if (callable_id == invalid_id && t.name == "Page" && (name == "empty" || name == "hasMore" || name == "hasPrevious")) {
            arity(0, 0); return finish_builtin(type_id("bool"), snake(name));
        }
        if (callable_id == invalid_id && (t.name == "List" || t.name == "Collection")) {
            const auto element = t.arguments[0];
            if (name == "count" || name == "size") { arity(0, 0); return finish_builtin(type_id("int"), "size"); }
            if (name == "empty" || name == "isEmpty") { arity(0, 0); return finish_builtin(type_id("bool"), "empty"); }
            if (t.name == "Collection") {
                if (name == "first" || name == "last") { arity(0, 0); return finish_builtin(element, name); }
                if (name == "at") { arity(1, 1); return finish_builtin(element, name, {type_id("int")}); }
                if (name == "values") { arity(0, 0); return finish_builtin(sequence("List", element), name); }
                if (name == "find") {
                    arity(1, 1);
                    const auto element_owner = owner_of(element);
                    if (element_owner == invalid_id || v.syntax_.declarations[declaration_ids.at(element_owner)].kind != DeclarationKind::model) {
                        report(e.origin, "Collection find requires model elements", "GNR2311");
                        return finish_builtin(optional(element), name);
                    }
                    const auto declaration = declaration_ids.at(element_owner);
                    return finish_builtin(optional(element), name, {relationship_key_type(declaration, primary_key(declaration), e.origin)});
                }
                if (name == "take" || name == "skip" || name == "chunk") {
                    arity(1, 1); return finish_builtin(name == "chunk" ? sequence("List", receiver) : receiver, name, {type_id("int")});
                }
                if (name == "contains" || name == "every" || name == "reject") {
                    arity(1, 1);
                    return finish_builtin(name == "reject" ? receiver : type_id("bool"), name,
                        {intern("Function", "auto", {element, type_id("bool")})});
                }
                if (name == "sortBy" || name == "unique" || name == "sum") {
                    arity(1, name == "sortBy" ? 2 : 1);
                    const auto callback = count ? expression(e.operands[1], intern("Function", "auto", {element, type_id("Value")})) : type_id("Callable");
                    const auto projected = type(callback).arguments.empty() ? type_id("Value") : type(callback).arguments.back();
                    if ((name == "sum" && !numeric(projected)) || (name != "sum" && !numeric(projected) && projected != type_id("string") && projected != type_id("bool")))
                        report(e.origin, "Collection projection must return " + std::string(name == "sum" ? "a number" : "a comparable scalar"), "GNR2311");
                    return finish_builtin(name == "sum" ? projected : receiver, snake(name), {callback, type_id("bool")});
                }
                if (name == "reduce") {
                    arity(2, 2);
                    const auto initial = count ? expression(e.operands[1]) : type_id("Value");
                    return finish_builtin(initial, name, {initial, intern("Function", "auto", {initial, element, initial})});
                }
            }
            if (name == "map" || name == "filter" || name == "each") {
                arity(1, 1); const auto callback = count ? expression(e.operands[1], intern("Function", "auto", {element, type_id("Value")})) : type_id("Callable");
                if (name == "filter" && (type(callback).arguments.empty() || type(callback).arguments.back() != type_id("bool"))) report(e.origin,"filter callback must return bool");
                if (name == "map" && !type(callback).arguments.empty() && type(callback).arguments.back() == type_id("void")) report(e.origin,"map callback must return a value; use each for void callbacks");
                const bool collection_filter = name == "filter" && t.name == "Collection";
                auto result = name == "each" ? type_id("void") : sequence(collection_filter ? "Collection" : "List", name == "map" && !type(callback).arguments.empty() ? type(callback).arguments.back() : element);
                callable_id = builtin(name, collection_filter ? name : "gungnir::language::runtime::" + name, result, {callback}); info.type = result; info.symbol = callable_id; info.argument_order = {0}; info.argument_conversions = {callback}; v.expressions_[e.operands[0]] = {type_id("Callable"), callable_id}; return result;
            }
        }
        if (callable_id == invalid_id && t.name == "string" && (name == "size" || name == "length" || name == "empty")) { arity(0,0); return finish_builtin(type_id(name == "empty" ? "bool" : "int"), name == "length" ? "size" : name); }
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


} // namespace gungnir::language
