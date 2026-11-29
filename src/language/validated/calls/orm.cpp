#include "../internal.hpp"

namespace gungnir::language {

// Relationship query methods (HasOne, HasMany, BelongsTo, ...).
auto ValidationEngine::call_relation_method(CallSite& site, const ResolvedType& t, bool relation_type) -> std::optional<TypeId> {
    const auto& e = site.e;
    const auto& callee = site.callee;
    auto& info = v.expressions_[site.id];
    auto& callable_id = site.callable_id;
    auto& receiver_expression = site.receiver_expression;
    auto& name = site.name;
    const auto count = site.count;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

// Model and Query builder methods.
auto ValidationEngine::call_query_method(CallSite& site, const ResolvedType& t, bool model) -> std::optional<TypeId> {
    const auto& e = site.e;
    const auto& callee = site.callee;
    auto& info = v.expressions_[site.id];
    auto& callable_id = site.callable_id;
    auto& receiver = site.receiver;
    auto& receiver_expression = site.receiver_expression;
    auto& name = site.name;
    const auto count = site.count;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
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
    return std::nullopt;
}

} // namespace gungnir::language
