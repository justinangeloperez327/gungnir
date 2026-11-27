#include "internal.hpp"

namespace gungnir::language {

auto ValidationEngine::relationship_type(const std::string& kind) -> std::string {
    auto result = kind;
    result.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(result.front())));
    return result;
}

auto ValidationEngine::primary_key(std::size_t declaration) const -> std::string {
    for (const auto& metadata : v.syntax_.declarations[declaration].metadata)
        if (metadata.name == "primaryKey") {
            const auto& value = v.syntax_.expressions[metadata.value];
            if (value.literal_type == "string") return value.text;
        }
    return "id";
}

auto ValidationEngine::foreign_key(const DeclarationSyntax& declaration, const std::string& key) -> std::string {
    auto result = snake(declaration.name);
    if (result.starts_with('_')) result.erase(0, 1);
    return result + "_" + key;
}

auto ValidationEngine::relationship_key_type(std::size_t declaration, const std::string& key, const Origin& origin) -> TypeId {
    const auto& model = v.syntax_.declarations[declaration];
    const auto field = std::find_if(model.fields.begin(), model.fields.end(),
        [&](const auto& value) { return value.name == key; });
    if (field == model.fields.end()) {
        report(origin, "Unknown relationship key '" + key + "' on " + model.name, "GNR2310");
        return type_id("int");
    }
    const auto previous_module = current_module;
    current_module = model.module;
    const auto result = unoptional(resolve(field->type));
    current_module = previous_module;
    if (result != type_id("int") && result != type_id("uint64") && result != type_id("string"))
        report(origin, "Relationship keys require integer or string attributes", "GNR2310");
    return result;
}

auto ValidationEngine::relationship_foreign_key(std::size_t declaration, const std::string& key,
                              TypeId value_type, const Origin& origin) -> void {
    auto& model = v.syntax_.declarations[declaration];
    auto field = std::find_if(model.fields.begin(), model.fields.end(),
        [&](const auto& value) { return value.name == key; });
    if (field == model.fields.end()) {
        model.fields.push_back({origin, key, {type(value_type).name, {}, false, origin}});
    } else if (field->inferred_type) {
        field->type.name = type(value_type).name;
        field->inferred_type = false;
    } else if (relationship_key_type(declaration, key, origin) != value_type) {
        report(origin, "Relationship foreign and local key types disagree for '" + key + "'", "GNR2310");
    }
}

auto ValidationEngine::index_relationships(std::size_t d) -> void {
    const auto& declaration = v.syntax_.declarations[d];
    current_module = declaration.module;
    current_owner = v.declarations_[d].symbol;
    for (const auto& relation : declaration.relationships) {
        RelationshipResolution resolved;
        const bool through = relation.kind == "hasOneThrough" || relation.kind == "hasManyThrough";
        if (relation.types.size() != (through ? 2 : 1)) {
            report(relation.origin, "Relationship requires a related model" +
                std::string(through ? " and an intermediate model" : ""), "GNR2310");
            continue;
        }
        const auto model_type = [&](const TypeSyntax& syntax) {
            const auto value = resolve(syntax);
            const auto owner = owner_of(value);
            if (type(value).optional || owner == invalid_id ||
                v.syntax_.declarations[declaration_ids.at(owner)].kind != DeclarationKind::model) {
                report(syntax.origin, "Relationships require non-optional model types", "GNR2310");
                return invalid_id;
            }
            return value;
        };
        resolved.related = model_type(relation.types[0]);
        if (through) resolved.through = model_type(relation.types[1]);
        if (resolved.related == invalid_id || (through && resolved.through == invalid_id)) continue;
        const auto related = declaration_ids.at(owner_of(resolved.related));
        const auto intermediate = through ? declaration_ids.at(owner_of(resolved.through)) : invalid_id;
        const auto parent_key = primary_key(d), related_key = primary_key(related);
        std::vector<std::string> names;
        if (relation.kind == "belongsToMany") {
            auto parent_name = foreign_key(declaration, ""); parent_name.pop_back();
            auto related_name = foreign_key(v.syntax_.declarations[related], ""); related_name.pop_back();
            names = {"pivotTable", "foreignPivotKey", "relatedPivotKey", "parentKey", "relatedKey"};
            resolved.keys = {std::min(parent_name, related_name) + "_" + std::max(parent_name, related_name),
                foreign_key(declaration, parent_key), foreign_key(v.syntax_.declarations[related], related_key),
                parent_key, related_key};
        } else if (through) {
            names = {"firstKey", "secondKey", "localKey", "secondLocalKey"};
            resolved.keys = {foreign_key(declaration, parent_key),
                foreign_key(v.syntax_.declarations[intermediate], primary_key(intermediate)),
                parent_key, primary_key(intermediate)};
        } else {
            names = {"foreignKey", relation.kind == "belongsTo" ? "ownerKey" : "localKey"};
            resolved.keys = {relation.kind == "belongsTo" ? relation.name + "_" + related_key : foreign_key(declaration, parent_key),
                relation.kind == "belongsTo" ? related_key : parent_key};
        }
        std::unordered_set<std::size_t> supplied;
        bool named = false;
        std::size_t position = 0;
        for (std::size_t a = 0; a < relation.arguments.size(); ++a) {
            const auto& argument = v.syntax_.expressions[relation.arguments[a]];
            std::size_t target = position++;
            if (!relation.argument_names[a].empty()) {
                named = true;
                const auto found = std::find(names.begin(), names.end(), relation.argument_names[a]);
                target = static_cast<std::size_t>(found - names.begin());
            } else if (named) report(argument.origin, "Positional relationship keys must precede named keys", "GNR2310");
            if (target >= names.size() || !supplied.insert(target).second) {
                report(argument.origin, "Unknown, duplicate, or excess relationship key", "GNR2310");
                continue;
            }
            if (argument.literal_type != "string" || !valid_identifier(argument.text)) {
                report(argument.origin, "Relationship keys must be constant attribute/table identifiers", "GNR2310");
                continue;
            }
            v.expressions_[relation.arguments[a]].type = type_id("string");
            resolved.keys[target] = argument.text;
        }
        const auto& keys = resolved.keys;
        if (relation.kind == "belongsToMany") {
            relationship_key_type(d, keys[3], relation.origin);
            relationship_key_type(related, keys[4], relation.origin);
        } else if (through) {
            relationship_foreign_key(intermediate, keys[0], relationship_key_type(d, keys[2], relation.origin), relation.origin);
            relationship_foreign_key(related, keys[1], relationship_key_type(intermediate, keys[3], relation.origin), relation.origin);
        } else if (relation.kind == "belongsTo") {
            relationship_foreign_key(d, keys[0], relationship_key_type(related, keys[1], relation.origin), relation.origin);
        } else {
            relationship_foreign_key(related, keys[0], relationship_key_type(d, keys[1], relation.origin), relation.origin);
        }
        v.declarations_[d].relationships.push_back(std::move(resolved));
    }
}


} // namespace gungnir::language
