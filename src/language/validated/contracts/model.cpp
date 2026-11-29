#include "../internal.hpp"

namespace gungnir::language {

// Model fields, metadata, primary key and lifecycle contracts.
auto ValidationEngine::contracts_model(std::size_t d) -> void {
    if (v.syntax_.declarations[d].kind != DeclarationKind::model) {
        return;
    }

    contracts_model_members(d);
    const auto settings = model_settings(d);
    contracts_model_casts(d);
    contracts_model_keys(d, settings);
    contracts_model_entries(d);
    contracts_model_lifecycle(d, settings);
}

// Field types must be persistable, and no member may collide with a
// generated native member.
auto ValidationEngine::contracts_model_members(std::size_t d) -> void {
    const auto& declaration = v.syntax_.declarations[d];
    const auto& resolved = v.declarations_[d];
    static const std::unordered_set<std::string> persistent{"int","uint64","double","decimal","bool","string","Decimal","Json"};
    for (std::size_t i = 0; i < declaration.fields.size(); ++i)
        if (!persistent.contains(type(v.symbols_[resolved.fields[i]].type).name))
            report(declaration.fields[i].origin,"Unsupported persistent model field type; use a supported scalar or Json cast", "GNR2308");
    // These identifiers are emitted as native C++ members, even if
    // they were not explicitly declared as Gungnir fields. Report
    // conflicts at the source instead of generating invalid C++.
    std::unordered_set<std::string> generated_members{
        "table", "connection", "fillable", "guarded", "hidden", "visible", "casts", "timestamps",
        "perPage", "createdAt", "updatedAt", "dateFormat", "default_with", "default_with_count", "touches", "soft_deletes"
    };
    for (const auto& metadata : declaration.metadata) {
        if (metadata.name == "softDeletes") {
            const auto& enabled = v.syntax_.expressions[metadata.value];
            if (enabled.literal_type == "bool" &&
                enabled.text == "true") {
                generated_members.insert("soft_deletes");
            }
        } else if (metadata.name == "with") generated_members.insert("default_with");
        else if (metadata.name == "withCount") generated_members.insert("default_with_count");
        else if (metadata.name != "attributes" && metadata.name != "appends" && model_metadata_names.contains(metadata.name)) {
            generated_members.insert(metadata.name);
        }
    }

    for (const auto* name : {"query","create","create_many","first_or_create","update_or_create","save","update","remove","force_remove","restore","touch","fresh","refresh","replicate","hydrate","fill","force_fill","attributes","serialized_attributes","attribute_value","primary_key_name","primary_key_value","primary_key_incrementing","table_name","connection_name","uses_timestamps","uses_soft_deletes","created_at_column","updated_at_column","deleted_at_column","timestamp_format","default_per_page","is_fillable","fillable_fields","has_attribute","serializes","dirty","is_dirty","dirty_fields","dirty_attributes","clean","exists","was_recently_created","trashed","mark_persisted","mark_missing","clear_recently_created","validate_persisted_identity","set_relation_count","relation_count","relation_names","relation_loaded","unload_relations","all","first","first_or_fail","paginate","find","find_or_fail","find_many","select","distinct","with","where","or_where","order_by","limit","take","offset","skip","with_deleted","only_deleted"}) generated_members.insert(name);
    const auto generated_member_conflict =
        [&](std::string_view name, const Origin& origin) {
            if (generated_members.contains(std::string{name})) {
                report(
                    origin,
                    "Model member '" + std::string{name} +
                        "' conflicts with generated ORM metadata",
                    "GNR2308"
                );
            }
        };
    for (const auto& field : declaration.fields)
        generated_member_conflict(field.name, field.origin);
    for (const auto& relation : declaration.relationships)
        generated_member_conflict(relation.name, relation.origin);
    for (const auto& method : declaration.methods)
        generated_member_conflict(method.name, method.origin);
}

// Reads key, timestamp and soft-delete settings from model metadata and
// reports malformed values.
auto ValidationEngine::model_settings(std::size_t d) -> ModelSettings {
    const auto& declaration = v.syntax_.declarations[d];
    ModelSettings settings;

    for (const auto& metadata : declaration.metadata) {
        const auto& expr =
            v.syntax_.expressions[metadata.value];

        if (metadata.name == "createdAt" && expr.literal_type == "string") settings.created = expr.text;
        if (metadata.name == "updatedAt" && expr.literal_type == "string") settings.updated = expr.text;
        if (metadata.name == "dateFormat" && expr.literal_type == "string") {
            bool escape = false;
            bool valid = !expr.text.empty();
            for (const auto c : expr.text) {
                if (escape) { escape = false; continue; }
                if (c == '\\') { escape = true; continue; }
                if (std::isalpha(static_cast<unsigned char>(c)) && std::string_view{"YymdHisuUv"}.find(c) == std::string_view::npos) valid = false;
            }
            if (!valid || escape) report(metadata.origin,"Unsupported or empty dateFormat", "GNR2308");
        }
        if ((metadata.name == "createdAt" || metadata.name == "updatedAt") && !valid_identifier(expr.text))
            report(metadata.origin,"Timestamp columns must name valid model attributes", "GNR2308");
        if (metadata.name == "primaryKey" && expr.literal_type == "string") settings.primary = expr.text;

        if (
            metadata.name == "incrementing" &&
            expr.literal_type == "bool"
        ) {
            settings.incrementing_explicit = true;
            settings.incrementing =
                expr.text == "true";
        }

        if (
            metadata.name == "timestamps" &&
            expr.literal_type == "bool"
        ) {
            settings.timestamps =
                expr.text == "true";
        }

        if (
            metadata.name == "softDeletes" &&
            expr.literal_type == "bool"
        ) {
            settings.soft_deletes =
                expr.text == "true";
        }
    }

    return settings;
}

// Declared type of model field `name`, or invalid_id.
auto ValidationEngine::model_field_type(std::size_t d, std::string_view name) -> TypeId {
    const auto& declaration = v.syntax_.declarations[d];
    const auto& resolved = v.declarations_[d];
    for (
        std::size_t i = 0;
        i < declaration.fields.size() &&
        i < resolved.fields.size();
        ++i
    ) {
        if (declaration.fields[i].name == name) {
            return v.symbols_[
                resolved.fields[i]
            ].type;
        }
    }

    return invalid_id;
}

// Cast metadata must agree with explicitly declared field types.
auto ValidationEngine::contracts_model_casts(std::size_t d) -> void {
    const auto& declaration = v.syntax_.declarations[d];
    // Metadata-only models synthesize cast-backed fields. When the
    // author explicitly declares a field, however, its type must
    // agree with the cast contract before C++ generation.
    for (const auto& metadata : declaration.metadata) {
        if (metadata.name != "casts") continue;
        const auto& entries = v.syntax_.expressions[metadata.value];
        if (entries.kind != SyntaxExpressionKind::object) continue;
        for (
            std::size_t i = 0;
            i < entries.operands.size() &&
                i < entries.argument_names.size();
            ++i
        ) {
            const auto name = entries.argument_names[i];
            const auto& cast = v.syntax_.expressions[entries.operands[i]];
            if (cast.literal_type != "string") continue;
            const auto expected = model_cast_type(cast.text);
            if (!expected) continue;

            const auto actual = model_field_type(d, name);
            if (
                actual != invalid_id &&
                type(actual).name != *expected
            ) {
                report(
                    metadata.origin,
                    "Cast '" + cast.text + "' for attribute '" +
                        name + "' conflicts with declared field type '" +
                        type(actual).name + "'",
                    "GNR2308"
                );
            }
        }
    }
}

// Primary key type, incrementing flag and timestamp column names.
auto ValidationEngine::contracts_model_keys(std::size_t d, const ModelSettings& settings) -> void {
    const auto& declaration = v.syntax_.declarations[d];
    const auto primary_type =
        model_field_type(d, settings.primary);

    if (
        primary_type == invalid_id ||
        type(primary_type).optional ||
        (
            type(primary_type).name != "int" &&
            type(primary_type).name != "uint64" &&
            type(primary_type).name != "string"
        )
    ) {
        report(
            declaration.origin,
            "Model primary key must be a non-optional int, uint64, or string attribute",
            "GNR2308"
        );
    }

    if (
        settings.incrementing_explicit &&
        settings.incrementing &&
        primary_type != invalid_id &&
        type(primary_type).name != "int" &&
        type(primary_type).name != "uint64"
    ) {
        report(
            declaration.origin,
            "incrementing=true requires an integer primary key",
            "GNR2308"
        );
    }

    if (settings.timestamps && (settings.created == settings.updated || settings.created == settings.primary || settings.updated == settings.primary ||
        (settings.soft_deletes && (settings.created == "deleted_at" || settings.updated == "deleted_at"))))
        report(declaration.origin,"Timestamp columns must be distinct from each other, the primary key and deleted_at", "GNR2308");
}

// appends/with/withCount/touches entries must name real members.
auto ValidationEngine::contracts_model_entries(std::size_t d) -> void {
    const auto& declaration = v.syntax_.declarations[d];
    const auto& resolved = v.declarations_[d];
    for (const auto& metadata : declaration.metadata) {
        const auto& entries = v.syntax_.expressions[metadata.value];
        if (metadata.name == "appends") {
            for (auto id : entries.operands) {
                const auto& name = v.syntax_.expressions[id].text;
                const auto method = std::find_if(declaration.methods.begin(),declaration.methods.end(),[&](const auto& m){ return m.name == name; });
                const auto index = static_cast<std::size_t>(method - declaration.methods.begin());
                static const std::unordered_set<std::string> outputs{"int","uint64","double","decimal","bool","string","Decimal","Json"};
                if (method == declaration.methods.end() || !outputs.contains(type(v.symbols_[resolved.methods[index].symbol].type).name) || !method->parameters.empty() || method->asynchronous || method->visibility != Visibility::public_ || method->result.name == "void")
                    report(metadata.origin,"appends requires public synchronous zero-argument accessor methods", "GNR2308");
            }
        }
        if (metadata.name == "with" || metadata.name == "withCount" || metadata.name == "touches") {
            for (auto id : entries.operands) {
                auto name = v.syntax_.expressions[id].text;
                if (metadata.name == "withCount" && model_field_type(d, name + "_count") != invalid_id)
                    report(metadata.origin,"Relationship count conflicts with a persistent attribute", "GNR2308");
                std::size_t target = declaration_ids.at(resolved.symbol);
                std::size_t start = 0;
                do {
                    const auto dot = name.find('.',start);
                    const auto part = name.substr(start,dot == std::string::npos ? dot : dot-start);
                    const auto& owner = v.syntax_.declarations[target];
                    const auto relation = std::find_if(owner.relationships.begin(),owner.relationships.end(),[&](const auto& r){return r.name == part;});
                    if (relation == owner.relationships.end() || (metadata.name != "with" && dot != std::string::npos)) { report(metadata.origin,"Unknown or unsupported relationship in " + metadata.name,"GNR2308"); break; }
                    const auto index = static_cast<std::size_t>(relation-owner.relationships.begin());
                    const auto related = declaration_ids.at(owner_of(v.declarations_[target].relationships[index].related));
                    if (metadata.name == "touches") {
                        bool timestamped = false;
                        for (const auto& setting : v.syntax_.declarations[related].metadata)
                            if (setting.name == "timestamps" && v.syntax_.expressions[setting.value].text == "true") timestamped = true;
                        if (relation->kind != "belongsTo" || !timestamped) report(metadata.origin,"touches requires a belongsTo parent with timestamps enabled", "GNR2308");
                    }
                    if (dot == std::string::npos) break;
                    start = dot+1; target = related;
                } while (true);
            }
        }
    }
}

// Timestamp and deleted_at columns must be optional strings.
auto ValidationEngine::contracts_model_lifecycle(std::size_t d, const ModelSettings& settings) -> void {
    const auto& declaration = v.syntax_.declarations[d];
    const auto lifecycle_string =
        [&](std::string_view name) {
            const auto id = model_field_type(d, name);

            return
                id != invalid_id &&
                type(id).name == "string" &&
                type(id).optional;
        };

    if (
        settings.timestamps &&
        (
            !lifecycle_string(settings.created) || !lifecycle_string(settings.updated)
        )
    ) {
        report(
            declaration.origin,
            "timestamps=true requires nullable string created_at and updated_at attributes",
            "GNR2308"
        );
    }

    if (
        settings.soft_deletes &&
        !lifecycle_string("deleted_at")
    ) {
        report(
            declaration.origin,
            "softDeletes=true requires a nullable string deleted_at attribute",
            "GNR2308"
        );
    }
}

} // namespace gungnir::language
