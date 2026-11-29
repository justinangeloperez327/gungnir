#include "../internal.hpp"

namespace gungnir::language {

// Error methods: message(), status(), type(), errors().
auto ValidationEngine::call_error_method(CallSite& site) -> std::optional<TypeId> {
    const auto& callee = site.callee;
    auto& info = v.expressions_[site.id];
    auto& receiver = site.receiver;
    auto& name = site.name;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
    if (error_type(unoptional(receiver)) && (name == "message" || name == "status" || name == "type" || name == "errors")) {
        if (callee.literal_type == "::") report(callee.origin,"Error methods require an instance", "GNR2380");
        arity(0,0);
        const auto result = finish_builtin(type_id(name == "errors" ? "Json" : name == "status" ? "int" : "string"), "gungnir::language::runtime::error_" + name);
        v.symbols_[info.symbol].receives_receiver = true;
        return result;
    }
    return std::nullopt;
}

} // namespace gungnir::language
