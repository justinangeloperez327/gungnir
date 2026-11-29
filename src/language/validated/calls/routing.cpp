#include "../internal.hpp"

namespace gungnir::language {

// Route:: static helpers (url, redirect, ...).
auto ValidationEngine::call_route_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& e = site.e;
    const auto& callee = site.callee;
    auto& name = site.name;
    const auto count = site.count;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

} // namespace gungnir::language
