#include "../internal.hpp"

namespace gungnir::language {

// Validator::make(...) and friends.
auto ValidationEngine::call_validator_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& e = site.e;
    const auto& callee = site.callee;
    auto& info = v.expressions_[site.id];
    auto& receiver_expression = site.receiver_expression;
    auto& name = site.name;
    const auto count = site.count;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

// ValidationResult methods.
auto ValidationEngine::call_validation_result_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& callee = site.callee;
    auto& name = site.name;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
    if (t.name == "ValidationResult") {
        if (callee.literal_type == "::") report(callee.origin,"Validation results require an instance", "GNR2330");
        if (name == "valid" || name == "failed") { arity(0,0); return finish_builtin(type_id("bool"), name); }
        if (name == "values") { arity(0,0); return finish_builtin(type_id("Json"), name); }
        if (name == "errors") { arity(0,0); return finish_builtin(intern("Map","std::unordered_map<gungnir::String,std::vector<gungnir::String>>",{type_id("string"),sequence("List",type_id("string"))}), name); }
    }
    return std::nullopt;
}

// UploadedFile methods.
auto ValidationEngine::call_uploaded_file_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& callee = site.callee;
    auto& name = site.name;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
    if (t.name == "UploadedFile") {
        if (callee.literal_type == "::") report(callee.origin,"Upload methods require an instance", "GNR2330");
        if (name == "field" || name == "name" || name == "contentType" || name == "bytes") { arity(0,0); return finish_builtin(type_id("string"), name == "name" ? "original_name" : name == "contentType" ? "media_type" : name); }
        if (name == "size") { arity(0,0); return finish_builtin(type_id("uint64"), name); }
    }
    return std::nullopt;
}

} // namespace gungnir::language
