#include "../internal.hpp"

namespace gungnir::language {

// Database::transaction(callback).
auto ValidationEngine::call_database_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& e = site.e;
    auto& name = site.name;
    const auto count = site.count;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

// Mail, PendingMail and Notifications methods.
auto ValidationEngine::call_mail_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& e = site.e;
    const auto& callee = site.callee;
    auto& name = site.name;
    const auto count = site.count;
    auto& argument_types = site.argument_types;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

// Config, Logger, Telemetry and Span methods.
auto ValidationEngine::call_application_service_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& e = site.e;
    const auto& callee = site.callee;
    auto& info = v.expressions_[site.id];
    auto& name = site.name;
    const auto count = site.count;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

// Events, Queue, Scheduler and ScheduledTask methods.
auto ValidationEngine::call_background_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& e = site.e;
    const auto& callee = site.callee;
    auto& info = v.expressions_[site.id];
    auto& name = site.name;
    const auto count = site.count;
    auto& argument_types = site.argument_types;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

// CacheLock methods.
auto ValidationEngine::call_cache_lock_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& callee = site.callee;
    auto& name = site.name;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
    if (t.name == "CacheLock") {
        if (callee.literal_type == "::") report(callee.origin,"Lock methods require an instance");
        if (name == "acquire" || name == "release") { arity(0,0); return finish_builtin(type_id("bool"), name); }
        if (name == "renew") { arity(0,1); return finish_builtin(type_id("bool"), name, {type_id("int")}); }
    }
    return std::nullopt;
}

// Cache, Storage and StorageDisk methods.
auto ValidationEngine::call_storage_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& e = site.e;
    const auto& callee = site.callee;
    auto& name = site.name;
    const auto count = site.count;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

// Authentication methods (attempt, login, logout, ...).
auto ValidationEngine::call_authentication_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& e = site.e;
    auto& name = site.name;
    const auto count = site.count;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

// Password hashing methods.
auto ValidationEngine::call_password_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& callee = site.callee;
    auto& name = site.name;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
    if (t.name == "Password") {
        if (name == "hash" || name == "verify" || name == "needsRehash") {
            if (callee.literal_type != "::") report(callee.origin,"Password APIs use static calls");
            arity(name == "verify" ? 2 : 1,name == "verify" ? 2 : 1);
            return finish_builtin(type_id(name == "hash" ? "string" : "bool"), "gungnir::language::runtime::password_" + snake(name), {type_id("string"),type_id("string")});
        }
    }
    return std::nullopt;
}

} // namespace gungnir::language
