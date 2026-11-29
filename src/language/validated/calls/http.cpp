#include "../internal.hpp"

namespace gungnir::language {

// Request methods.
auto ValidationEngine::call_request_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& e = site.e;
    auto& info = v.expressions_[site.id];
    auto& callable_id = site.callable_id;
    auto& name = site.name;
    const auto count = site.count;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

// Response builder methods.
auto ValidationEngine::call_response_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    auto& callable_id = site.callable_id;
    auto& receiver_expression = site.receiver_expression;
    auto& name = site.name;
    const auto count = site.count;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

// Json, Value and Data accessors.
auto ValidationEngine::call_json_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    auto& callable_id = site.callable_id;
    auto& name = site.name;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
    if (callable_id == invalid_id && (t.name == "Json" || t.name == "Value" || t.name == "Data")) {
        if (name == "string" || name == "dump") { arity(0,0); return finish_builtin(type_id("string"), name); }
        if (name == "get") { arity(1,1); return finish_builtin(optional(type_id("Json")), "find", {type_id("string")}); }
        if (name == "asArray") { arity(0,0); return finish_builtin(sequence("List",type_id("Json")), "as_array"); }
        if (name == "asObject") { arity(0,0); return finish_builtin(intern("Map", "std::unordered_map<gungnir::String,gungnir::Json>", {type_id("string"),type_id("Json")}), "as_object"); }
        static const std::unordered_set<std::string> states{"isNull","isBoolean","isInteger","isNumber","isString","isArray","isObject"};
        if (states.contains(name)) { arity(0,0); return finish_builtin(type_id("bool"), snake(name)); }
    }
    return std::nullopt;
}

// Session methods.
auto ValidationEngine::call_session_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    auto& callable_id = site.callable_id;
    auto& name = site.name;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
    if (callable_id == invalid_id && t.name == "Session") {
        if (name == "id") { arity(0,0); return finish_builtin(type_id("string"), name); }
        if (name == "get" || name == "flashed" || name == "has") { arity(1,1); return finish_builtin(type_id(name == "has" ? "bool" : "string"), name, {type_id("string")}); }
        if (name == "put" || name == "flash") { arity(2,2); return finish_builtin(type_id("void"), name, {type_id("string"),type_id("string")}); }
        if (name == "forget") { arity(1,1); return finish_builtin(type_id("void"), name, {type_id("string")}); }
        if (name == "clear" || name == "invalidate" || name == "regenerate") { arity(0,0); return finish_builtin(type_id("void"), name); }
        if (name == "regenerated") { arity(0,0); return finish_builtin(type_id("bool"), name); }
        if (name == "values") { arity(0,0); return finish_builtin(intern("Map", "std::unordered_map<gungnir::String,gungnir::String>", {type_id("string"),type_id("string")}), name); }
    }
    return std::nullopt;
}

// Response cookie() and withoutCookie().
auto ValidationEngine::call_response_cookie_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& e = site.e;
    auto& info = v.expressions_[site.id];
    auto& callable_id = site.callable_id;
    auto& receiver_expression = site.receiver_expression;
    auto& name = site.name;
    const auto count = site.count;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

} // namespace gungnir::language
