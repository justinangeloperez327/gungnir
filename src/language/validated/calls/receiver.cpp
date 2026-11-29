#include "../internal.hpp"

namespace gungnir::language {

// Builtin methods on framework receivers (Database, Mail, Cache, Request,
// models, queries, collections, ...). Returns nullopt when `name` is not a
// builtin of the receiver type, leaving `site.callable_id` for the caller.
auto ValidationEngine::call_receiver_method(CallSite& site) -> std::optional<TypeId> {
    const auto& callee = site.callee;
    auto& info = v.expressions_[site.id];
    auto& callable_id = site.callable_id;
    auto& receiver = site.receiver;
    auto& name = site.name;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
    const auto t = type(unoptional(receiver));
    if (auto value = call_error_method(site)) return *value;
    if (auto value = call_database_method(site, t)) return *value;
    if (auto value = call_mail_method(site, t)) return *value;
    if (auto value = call_application_service_method(site, t)) return *value;
    if (auto value = call_background_method(site, t)) return *value;
    if (auto value = call_validator_method(site, t)) return *value;
    if (auto value = call_validation_result_method(site, t)) return *value;
    if (auto value = call_uploaded_file_method(site, t)) return *value;
    if (auto value = call_route_method(site, t)) return *value;
    if (auto value = call_cache_lock_method(site, t)) return *value;
    if (auto value = call_storage_method(site, t)) return *value;
    if (auto value = call_authentication_method(site, t)) return *value;
    if (auto value = call_password_method(site, t)) return *value;
    for (const auto& binding : options.native_callables) if (binding.owner == t.name && binding.name == name) {
        ResolvedSymbol callable{ResolvedSymbolKind::builtin, name, binding.cpp_name, resolve({binding.result}), owner_of(receiver), true, binding.asynchronous};
        for (const auto& parameter : binding.parameters) { callable.parameters.push_back(resolve({parameter.type})); callable.parameter_names.push_back(parameter.name); callable.defaults.push_back(parameter.optional ? invalid_id - 1 : invalid_id); }
        callable_id = symbol(std::move(callable)); break;
    }
    if (auto value = call_schema_method(site, t)) return *value;
    if (callable_id == invalid_id && t.name == "Decimal" && (name == "string" || name == "toDouble")) { arity(0,0); return finish_builtin(type_id(name == "string" ? "string" : "double"), name == "string" ? "string" : "to_double"); }
    if (auto value = call_request_method(site, t)) return *value;
    if (auto value = call_response_method(site, t)) return *value;
    if (auto value = call_json_method(site, t)) return *value;
    if (auto value = call_session_method(site, t)) return *value;
    if (callable_id == invalid_id && t.name == "AuthIdentity" && name == "role") { arity(1,1); return finish_builtin(type_id("bool"), name, {type_id("string")}); }
    if (auto value = call_response_cookie_method(site, t)) return *value;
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
    if (auto value = call_relation_method(site, t, relation_type)) return *value;
    if (auto value = call_query_method(site, t, model)) return *value;
    if (callable_id == invalid_id && t.name == "Page" && (name == "empty" || name == "hasMore" || name == "hasPrevious")) {
        arity(0, 0); return finish_builtin(type_id("bool"), snake(name));
    }
    if (auto value = call_collection_method(site, t)) return *value;
    if (callable_id == invalid_id && t.name == "string" && (name == "size" || name == "length" || name == "empty")) { arity(0,0); return finish_builtin(type_id(name == "empty" ? "bool" : "int"), name == "length" ? "size" : name); }
    return std::nullopt;
}

} // namespace gungnir::language
