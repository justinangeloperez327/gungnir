#include "../internal.hpp"

namespace gungnir::language {

// List and Collection methods.
auto ValidationEngine::call_collection_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    const auto& e = site.e;
    auto& info = v.expressions_[site.id];
    auto& callable_id = site.callable_id;
    auto& receiver = site.receiver;
    auto& name = site.name;
    const auto count = site.count;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

} // namespace gungnir::language
