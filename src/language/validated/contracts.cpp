#include "internal.hpp"

namespace gungnir::language {

auto ValidationEngine::contracts(std::size_t d) -> void {
    auto& declaration = v.syntax_.declarations[d];
    auto& resolved = v.declarations_[d];

    const auto method_index = [&](std::string_view name) {
        const auto found = std::find_if(
            declaration.methods.begin(),
            declaration.methods.end(),
            [&](const auto& method) {
                return method.name == name;
            }
        );

        return found == declaration.methods.end()
            ? invalid_id
            : static_cast<std::size_t>(
                found - declaration.methods.begin()
            );
    };

    const auto is_model_type = [&](TypeId id) {
        if (id == invalid_id || type(id).optional) {
            return false;
        }

        const auto owner = owner_of(id);

        return
            owner != invalid_id &&
            v.syntax_.declarations[
                declaration_ids.at(owner)
            ].kind == DeclarationKind::model;
    };

    if (declaration.kind == DeclarationKind::event) {
        if (
            !declaration.methods.empty() ||
            !declaration.metadata.empty() ||
            std::any_of(
                declaration.fields.begin(),
                declaration.fields.end(),
                [](const auto& field) {
                    return field.injection;
                }
            )
        ) {
            report(
                declaration.origin,
                "Events contain immutable data fields only",
                "GNR2305"
            );
        }
    }

    if (declaration.kind == DeclarationKind::middleware) {
        const auto index = method_index("handle");

        if (index == invalid_id) {
            report(
                declaration.origin,
                "Middleware requires handle(Request request, Next next)",
                "GNR2301"
            );
        } else {
            const auto& method = declaration.methods[index];
            const auto& function =
                v.symbols_[resolved.methods[index].symbol];

            const bool parameters_valid =
                function.parameters.size() == 2 &&
                function.parameters[0] == type_id("Request") &&
                function.parameters[1] == type_id("Next");

            const bool defaults_valid =
                std::none_of(
                    method.parameters.begin(),
                    method.parameters.end(),
                    [](const auto& parameter) {
                        return parameter.default_value != invalid_id;
                    }
                );

            if (
                method.visibility != Visibility::public_ ||
                !parameters_valid ||
                !defaults_valid ||
                function.type != type_id("Response")
            ) {
                report(
                    method.origin,
                    "Middleware handle must be public and have the contract Response handle(Request, Next); async handle uses the same logical Response result",
                    "GNR2301"
                );
            }
        }
    }

    if (declaration.kind == DeclarationKind::migration) {
        for (const auto& name : {"up", "down"}) {
            const auto index = method_index(name);

            if (index == invalid_id) {
                report(
                    declaration.origin,
                    "Migration requires public synchronous void up() and down() methods",
                    "GNR2302"
                );
                continue;
            }

            const auto& method = declaration.methods[index];
            const auto& function =
                v.symbols_[resolved.methods[index].symbol];

            if (
                method.visibility != Visibility::public_ ||
                method.asynchronous ||
                !method.parameters.empty() ||
                function.type != type_id("void")
            ) {
                report(
                    method.origin,
                    "Migration requires public synchronous void up() and down() methods",
                    "GNR2302"
                );
            }
        }
    }

    if (
        declaration.kind == DeclarationKind::listener ||
        declaration.kind == DeclarationKind::job
    ) {
        const auto index = method_index("handle");

        if (index == invalid_id) {
            report(
                declaration.origin,
                declaration.kind == DeclarationKind::listener
                    ? "Listener requires handle(Event event)"
                    : "Job requires handle()",
                "GNR2303"
            );
        } else {
            const auto& method = declaration.methods[index];
            const auto& function =
                v.symbols_[resolved.methods[index].symbol];

            if (
                method.visibility != Visibility::public_ ||
                function.type != type_id("void")
            ) {
                report(
                    method.origin,
                    "Listener and job handle methods must be public and return void",
                    "GNR2303"
                );
            }

            if (declaration.kind == DeclarationKind::listener) {
                const bool one_event =
                    function.parameters.size() == 1 &&
                    !type(function.parameters[0]).optional;

                bool event_type = false;

                if (one_event) {
                    const auto owner =
                        owner_of(function.parameters[0]);

                    event_type =
                        owner != invalid_id &&
                        v.syntax_.declarations[
                            declaration_ids.at(owner)
                        ].kind == DeclarationKind::event;
                }

                if (
                    !one_event ||
                    !event_type ||
                    (!method.parameters.empty() &&
                     method.parameters[0].default_value != invalid_id)
                ) {
                    report(
                        method.origin,
                        "Listener handle requires one non-optional event parameter without a default value",
                        "GNR2303"
                    );
                }
            } else if (!method.parameters.empty()) {
                report(
                    method.origin,
                    "Job handle() does not accept parameters",
                    "GNR2303"
                );
            }
        }
    }

    if (declaration.kind == DeclarationKind::policy) {
        std::size_t abilities = 0;

        for (
            std::size_t m = 0;
            m < declaration.methods.size();
            ++m
        ) {
            const auto& method = declaration.methods[m];

            if (method.visibility != Visibility::public_) {
                continue;
            }

            ++abilities;

            const auto& function =
                v.symbols_[resolved.methods[m].symbol];

            const bool defaults_valid =
                std::none_of(
                    method.parameters.begin(),
                    method.parameters.end(),
                    [](const auto& parameter) {
                        return parameter.default_value != invalid_id;
                    }
                );

            if (
                method.asynchronous ||
                function.parameters.size() != 2 ||
                !defaults_valid ||
                function.type != type_id("Decision") ||
                !is_model_type(
                    function.parameters.size() > 0
                        ? function.parameters[0]
                        : invalid_id
                ) ||
                !is_model_type(
                    function.parameters.size() > 1
                        ? function.parameters[1]
                        : invalid_id
                )
            ) {
                report(
                    method.origin,
                    "Public policy abilities must be synchronous Decision methods with exactly two non-optional model parameters: actor and resource",
                    "GNR2304"
                );
            }
        }

        if (abilities == 0) {
            report(
                declaration.origin,
                "Policy requires at least one public actor/resource ability",
                "GNR2304"
            );
        }
    }

    if (declaration.kind == DeclarationKind::notification) {
        const auto via_index = method_index("via");

        if (via_index == invalid_id) {
            report(
                declaration.origin,
                "Notification requires public synchronous via(Recipient recipient)",
                "GNR2306"
            );
        } else {
            const auto& via = declaration.methods[via_index];
            const auto& via_function =
                v.symbols_[resolved.methods[via_index].symbol];

            const bool recipient_valid =
                via_function.parameters.size() == 1 &&
                is_model_type(via_function.parameters[0]);

            const bool default_free =
                via.parameters.size() == 1 &&
                via.parameters[0].default_value == invalid_id;

            if (
                via.visibility != Visibility::public_ ||
                via.asynchronous ||
                !recipient_valid ||
                !default_free ||
                via_function.type !=
                    sequence("List", type_id("string"))
            ) {
                report(
                    via.origin,
                    "Notification via must be public, synchronous, accept one non-optional model recipient, and return List<string>",
                    "GNR2306"
                );
            }

            for (
                std::size_t m = 0;
                m < declaration.methods.size();
                ++m
            ) {
                const auto& method = declaration.methods[m];

                if (
                    method.name != "toMail" &&
                    method.name != "toDatabase"
                ) {
                    continue;
                }

                const auto& function =
                    v.symbols_[resolved.methods[m].symbol];

                if (
                    method.visibility != Visibility::public_ ||
                    method.asynchronous ||
                    function.parameters != via_function.parameters ||
                    method.parameters.size() != 1 ||
                    method.parameters[0].default_value != invalid_id
                ) {
                    report(
                        method.origin,
                        "Notification payload methods must use the same public synchronous recipient contract as via()",
                        "GNR2306"
                    );
                    continue;
                }

                if (method.name == "toMail") {
                    const auto owner = owner_of(function.type);

                    if (
                        owner == invalid_id ||
                        v.syntax_.declarations[
                            declaration_ids.at(owner)
                        ].kind != DeclarationKind::mail
                    ) {
                        report(
                            method.origin,
                            "Notification toMail must return a structured mail declaration",
                            "GNR2306"
                        );
                    }
                } else if (
                    type(function.type).name != "Json" &&
                    type(function.type).name != "Data"
                ) {
                    report(
                        method.origin,
                        "Notification toDatabase must return Json",
                        "GNR2306"
                    );
                }
            }
        }
    }

    if (declaration.kind == DeclarationKind::mail) {
        const auto subject_index = method_index("subject");

        if (subject_index == invalid_id) {
            report(
                declaration.origin,
                "Mail requires subject()",
                "GNR2307"
            );
        }

        bool has_html = false;
        bool has_content = false;

        for (
            std::size_t m = 0;
            m < declaration.methods.size();
            ++m
        ) {
            const auto& method = declaration.methods[m];

            if (
                method.name != "subject" &&
                method.name != "text" &&
                method.name != "html" &&
                method.name != "content"
            ) {
                continue;
            }

            const auto& function =
                v.symbols_[resolved.methods[m].symbol];

            if (
                method.asynchronous ||
                !method.parameters.empty()
            ) {
                report(
                    method.origin,
                    "Mail composition methods must be synchronous and parameterless",
                    "GNR2307"
                );
            }

            if (
                (method.name == "subject" ||
                 method.name == "text" ||
                 method.name == "html") &&
                function.type != type_id("string")
            ) {
                report(
                    method.origin,
                    "Mail subject/text/html methods must return string",
                    "GNR2307"
                );
            }

            if (
                method.name == "content" &&
                function.type != type_id("Response")
            ) {
                report(
                    method.origin,
                    "Mail content() must return Response",
                    "GNR2307"
                );
            }

            has_html |= method.name == "html";
            has_content |= method.name == "content";
        }

        if (has_html && has_content) {
            report(
                declaration.origin,
                "Mail cannot declare both html() and content(); choose one HTML body source",
                "GNR2307"
            );
        }
    }

    std::unordered_set<std::string> metadata_names;
    static const std::unordered_set<std::string>
        metadata_allowed{
            "table",
            "connection",
            "fillable",
            "hidden",
            "visible",
            "casts",
            "timestamps",
            "softDeletes",
            "primaryKey",
            "incrementing", "guarded", "perPage", "createdAt", "updatedAt", "dateFormat",
            "attributes", "appends", "with", "withCount", "touches"
        };

    for (const auto& metadata : declaration.metadata) {
        if (declaration.kind == DeclarationKind::listener && metadata.name == "priority") {
            if (!metadata_names.insert(metadata.name).second) report(metadata.origin,"Duplicate listener priority", "GNR2308");
            if (std::any_of(declaration.fields.begin(),declaration.fields.end(),[](const auto& field){return field.name == "priority";}) || std::any_of(declaration.methods.begin(),declaration.methods.end(),[](const auto& method){return method.name == "priority";})) report(metadata.origin,"Listener priority metadata conflicts with a member", "GNR2308");
            const auto priority = integer_constant(metadata.value);
            if (!priority || *priority < std::numeric_limits<int>::min() || *priority > std::numeric_limits<int>::max()) report(metadata.origin,"Listener priority requires an integer literal in the native int range", "GNR2308");
            expression(metadata.value); continue;
        }

        if (
            declaration.kind != DeclarationKind::model ||
            !metadata_allowed.contains(metadata.name)
        ) {
            report(
                metadata.origin,
                "Unknown framework metadata '" +
                    metadata.name + "'",
                "GNR2308"
            );
            continue;
        }

        if (!metadata_names.insert(metadata.name).second) {
            report(
                metadata.origin,
                "Duplicate metadata '" +
                    metadata.name + "'",
                "GNR2308"
            );
        }

        const auto& expr =
            v.syntax_.expressions[metadata.value];

        if (
            metadata.name == "fillable" ||
            metadata.name == "hidden" ||
            metadata.name == "visible" || metadata.name == "guarded" || metadata.name == "appends" ||
            metadata.name == "with" || metadata.name == "withCount" || metadata.name == "touches"
        ) {
            if (expr.kind != SyntaxExpressionKind::list) {
                report(
                    metadata.origin,
                    "Attribute metadata requires a constant string list",
                    "GNR2308"
                );
            }

            std::unordered_set<std::string> attribute_names;
            for (auto id : expr.operands) {
                const auto& item = v.syntax_.expressions[id];
                if (item.literal_type != "string") {
                    report(
                        metadata.origin,
                        "Attribute names must be string constants",
                        "GNR2308"
                    );
                } else if (!attribute_names.insert(item.text).second) {
                    report(
                        metadata.origin,
                        "Duplicate attribute '" + item.text +
                            "' in " + metadata.name,
                        "GNR2308"
                    );
                }
            }
        } else if (metadata.name == "perPage") {
            const auto number = integer_constant(metadata.value);
            if (!number || *number <= 0)
                report(metadata.origin,"perPage must be a positive integer", "GNR2308");
        } else if (metadata.name == "attributes") {
            if (expr.kind != SyntaxExpressionKind::object) {
                report(metadata.origin,"attributes requires a constant object", "GNR2308");
                continue;
            }
            std::unordered_set<std::string> names;
            std::function<bool(SyntaxId)> constant = [&](SyntaxId id) {
                const auto& value = v.syntax_.expressions[id];
                if (value.kind == SyntaxExpressionKind::literal) return true;
                if (value.kind == SyntaxExpressionKind::unary && (value.text == "-" || value.text == "+")) return constant(value.operands[0]);
                if (value.kind != SyntaxExpressionKind::object && value.kind != SyntaxExpressionKind::list) return false;
                return std::all_of(value.operands.begin(),value.operands.end(),constant);
            };
            for (std::size_t i=0; i<expr.operands.size(); ++i) {
                if (!valid_identifier(expr.argument_names[i]) || !names.insert(expr.argument_names[i]).second)
                    report(metadata.origin,"Invalid or duplicate default attribute", "GNR2308");
                if (!constant(expr.operands[i])) report(metadata.origin,"Model defaults require constant values", "GNR2308");
            }
        } else if (metadata.name == "casts") {
            if (expr.kind != SyntaxExpressionKind::object) {
                report(
                    metadata.origin,
                    "casts requires a constant object",
                    "GNR2308"
                );
                continue;
            }

            std::unordered_set<std::string> cast_names;
            for (std::size_t i = 0; i < expr.operands.size(); ++i) {
                const auto id = expr.operands[i];
                if (
                    v.syntax_.expressions[id].literal_type !=
                        "string" ||
                    !model_cast_type(v.syntax_.expressions[id].text)
                ) {
                    report(
                        metadata.origin,
                        "Unknown model cast",
                        "GNR2308"
                    );
                }
                if (
                    i < expr.argument_names.size() &&
                    !cast_names.insert(expr.argument_names[i]).second
                ) {
                    report(
                        metadata.origin,
                        "Duplicate cast for attribute '" +
                            expr.argument_names[i] + "'",
                        "GNR2308"
                    );
                }
            }
        } else if (
            metadata.name == "timestamps" ||
            metadata.name == "softDeletes" ||
            metadata.name == "incrementing"
        ) {
            if (expr.literal_type != "bool") {
                report(
                    metadata.origin,
                    "Metadata requires a boolean constant",
                    "GNR2308"
                );
            }
        } else if (expr.literal_type != "string") {
            report(
                metadata.origin,
                "Metadata requires a string constant",
                "GNR2308"
            );
        }

        if (
            (metadata.name == "table" ||
             metadata.name == "connection") &&
            expr.literal_type == "string" &&
            expr.text.empty()
        ) {
            report(
                metadata.origin,
                metadata.name +
                    " metadata cannot be empty",
                "GNR2308"
            );
        }

        if (
            metadata.name == "primaryKey" &&
            expr.literal_type == "string" &&
            !valid_identifier(expr.text)
        ) {
            report(
                metadata.origin,
                "primaryKey must name a valid model attribute",
                "GNR2308"
            );
        }

        expression(metadata.value);
    }

    if (declaration.kind == DeclarationKind::model) {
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
            else if (metadata.name != "attributes" && metadata.name != "appends" && metadata_allowed.contains(metadata.name)) {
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

        std::string primary = "id";
        bool incrementing = true;
        bool incrementing_explicit = false;
        bool timestamps = false;
        bool soft_deletes = false;
        std::string created = "created_at", updated = "updated_at";

        for (const auto& metadata : declaration.metadata) {
            const auto& expr =
                v.syntax_.expressions[metadata.value];

            if (metadata.name == "createdAt" && expr.literal_type == "string") created = expr.text;
            if (metadata.name == "updatedAt" && expr.literal_type == "string") updated = expr.text;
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
            if (metadata.name == "primaryKey" && expr.literal_type == "string") primary = expr.text;

            if (
                metadata.name == "incrementing" &&
                expr.literal_type == "bool"
            ) {
                incrementing_explicit = true;
                incrementing =
                    expr.text == "true";
            }

            if (
                metadata.name == "timestamps" &&
                expr.literal_type == "bool"
            ) {
                timestamps =
                    expr.text == "true";
            }

            if (
                metadata.name == "softDeletes" &&
                expr.literal_type == "bool"
            ) {
                soft_deletes =
                    expr.text == "true";
            }
        }

        const auto field_type = [&](std::string_view name) {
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
        };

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

                const auto actual = field_type(name);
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

        const auto primary_type =
            field_type(primary);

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
            incrementing_explicit &&
            incrementing &&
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

        if (timestamps && (created == updated || created == primary || updated == primary ||
            (soft_deletes && (created == "deleted_at" || updated == "deleted_at"))))
            report(declaration.origin,"Timestamp columns must be distinct from each other, the primary key and deleted_at", "GNR2308");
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
                    if (metadata.name == "withCount" && field_type(name + "_count") != invalid_id)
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

        const auto lifecycle_string =
            [&](std::string_view name) {
                const auto id = field_type(name);

                return
                    id != invalid_id &&
                    type(id).name == "string" &&
                    type(id).optional;
            };

        if (
            timestamps &&
            (
                !lifecycle_string(created) || !lifecycle_string(updated)
            )
        ) {
            report(
                declaration.origin,
                "timestamps=true requires nullable string created_at and updated_at attributes",
                "GNR2308"
            );
        }

        if (
            soft_deletes &&
            !lifecycle_string("deleted_at")
        ) {
            report(
                declaration.origin,
                "softDeletes=true requires a nullable string deleted_at attribute",
                "GNR2308"
            );
        }
    }
}


} // namespace gungnir::language
