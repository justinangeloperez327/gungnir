#include "internal.hpp"

namespace gungnir::language {

auto ValidationEngine::index() -> void {
    for (std::size_t m = 0; m < v.syntax_.modules.size(); ++m) {
        const auto& module = v.syntax_.modules[m];
        std::size_t component = 0; while (component < module.name.size()) { const auto end = module.name.find('.',component); if (!valid_identifier(module.name.substr(component,end == std::string::npos ? end : end-component))) report(module.origin,"Module component conflicts with a reserved native identifier"); if (end == std::string::npos) break; component = end+1; }
        if (!modules.emplace(module.name, m).second) report(module.origin, "Duplicate module '" + module.name + "'", "GNR2102");
        std::unordered_set<std::string> aliases;
        for (const auto& import : module.imports) if (!import.alias.empty() && !aliases.insert(import.alias).second) report(import.origin, "Duplicate import alias '" + import.alias + "'", "GNR2103");
    }
    std::vector<unsigned> state(v.syntax_.modules.size());
    std::function<void(std::size_t)> visit = [&](std::size_t m) {
        if (state[m] == 2) return;
        if (state[m] == 1) { report(v.syntax_.modules[m].origin, "Circular module dependency", "GNR2104"); return; }
        state[m] = 1;
        for (const auto& import : v.syntax_.modules[m].imports) {
            const auto found = modules.find(import.module);
            if (found == modules.end()) report(import.origin, "Module not found: " + import.module, "GNR2106"); else visit(found->second);
        }
        state[m] = 2; v.module_order_.push_back(m);
    };
    std::vector<std::pair<std::string,std::size_t>> ordered(modules.begin(), modules.end()); std::sort(ordered.begin(), ordered.end()); for (const auto& [_, m] : ordered) visit(m);
    for (std::size_t d = 0; d < v.syntax_.declarations.size(); ++d) {
        const auto& declaration = v.syntax_.declarations[d]; current_module = declaration.module;
        if (type_id(declaration.name) != invalid_id) report(declaration.origin,"Declaration conflicts with a prelude type", "GNR2207");
        if (!valid_identifier(declaration.name)) report(declaration.origin,"Declaration name conflicts with a reserved native identifier");
        const auto qualified = namespace_name(v.syntax_.modules[current_module].name) + "::" + declaration.name;
        const auto value_type = declaration.kind == DeclarationKind::function ? type_id("Callable") : intern(qualified, qualified);
        const auto id = symbol({ResolvedSymbolKind::declaration, declaration.name, qualified, value_type});
        v.declarations_[d].symbol = id; declaration_ids[id] = d;
        if (!declarations.emplace(std::to_string(current_module) + ":" + declaration.name, id).second) report(declaration.origin, "Duplicate declaration '" + declaration.name + "'", "GNR2207");
        for (const auto& import : v.syntax_.modules[current_module].imports) if (import.alias == declaration.name) report(import.origin, "Import alias conflicts with a declaration", "GNR2103");
    }
    for (std::size_t d = 0; d < v.syntax_.declarations.size(); ++d) {
        auto& declaration = v.syntax_.declarations[d];
        // Metadata-only models still expose conventional typed attributes.
        // Lifecycle metadata also implies concrete ORM fields so the
        // generated model and the runtime contract cannot drift apart.
        if (declaration.kind == DeclarationKind::model) {
            std::set<std::string> attributes;
            std::unordered_map<std::string, std::string> casts;
            bool timestamps = false;
            bool soft_deletes = false;
            std::string primary = "id", created = "created_at", updated = "updated_at";
            std::unordered_map<std::string, SyntaxId> defaults;
            for (const auto& metadata : declaration.metadata) {
                const auto& value = v.syntax_.expressions[metadata.value];
                if ((metadata.name == "createdAt" || metadata.name == "updatedAt") && value.literal_type == "string" && !valid_identifier(value.text)) report(metadata.origin,"Timestamp columns must name valid model attributes", "GNR2308");
                if (metadata.name == "createdAt" && value.literal_type == "string") created = value.text;
                if (metadata.name == "updatedAt" && value.literal_type == "string") updated = value.text;
                if (metadata.name == "attributes" && value.kind == SyntaxExpressionKind::object)
                    for (std::size_t i = 0; i < value.operands.size(); ++i) {
                        defaults.insert_or_assign(value.argument_names[i], value.operands[i]);
                        attributes.insert(value.argument_names[i]);
                    }
            }

            for (const auto& metadata : declaration.metadata) {
                const auto& expression =
                    v.syntax_.expressions[metadata.value];

                if (
                    metadata.name == "fillable" ||
                    metadata.name == "hidden" ||
                    metadata.name == "visible" || metadata.name == "guarded"
                ) {
                    for (auto id : expression.operands) {
                        const auto& item =
                            v.syntax_.expressions[id];

                        if (item.literal_type == "string" && item.text != "*") {
                            attributes.insert(item.text);
                        }
                    }
                }

                if (metadata.name == "casts") {
                    for (
                        std::size_t i = 0;
                        i < expression.argument_names.size() &&
                        i < expression.operands.size();
                        ++i
                    ) {
                        const auto& value =
                            v.syntax_.expressions[
                                expression.operands[i]
                            ];

                        attributes.insert(
                            expression.argument_names[i]
                        );

                        if (value.literal_type == "string") {
                            casts.insert_or_assign(
                                expression.argument_names[i],
                                value.text
                            );
                        }
                    }
                }

                if (
                    metadata.name == "primaryKey" &&
                    expression.literal_type == "string"
                ) {
                    primary = expression.text;
                }

                if (
                    metadata.name == "timestamps" &&
                    expression.literal_type == "bool" &&
                    expression.text == "true"
                ) {
                    timestamps = true;
                }

                if (
                    metadata.name == "softDeletes" &&
                    expression.literal_type == "bool" &&
                    expression.text == "true"
                ) {
                    soft_deletes = true;
                }
            }

            attributes.insert(primary);

            if (timestamps) {
                attributes.insert(created);
                attributes.insert(updated);
            }

            if (soft_deletes) {
                attributes.insert("deleted_at");
            }

            const auto cast_type = [&](const std::string& name) {
                const auto found = casts.find(name);

                if (found == casts.end()) {
                    if (const auto initial = defaults.find(name); initial != defaults.end()) {
                        const auto& value = v.syntax_.expressions[initial->second];
                        if (value.literal_type == "bool" || value.literal_type == "int" || value.literal_type == "double") return value.literal_type;
                        if (value.kind == SyntaxExpressionKind::unary && !value.operands.empty()) return v.syntax_.expressions[value.operands[0]].literal_type;
                        if (value.kind == SyntaxExpressionKind::object || value.kind == SyntaxExpressionKind::list) return std::string{"Json"};
                    }
                    return name == primary ? std::string{"int"} : std::string{"string"};
                }

                const auto resolved = model_cast_type(found->second);
                return resolved ? std::string{*resolved} : std::string{"string"};
            };

            for (const auto& method : declaration.methods)
                if (appended(declaration, method.name)) attributes.erase(method.name);
            for (const auto& relation : declaration.relationships) attributes.erase(relation.name + "_count");
            for (auto& field : declaration.fields) {
                if (const auto initial = defaults.find(field.name); initial != defaults.end()) {
                    if (field.initializer != invalid_id) report(field.origin,"Default is declared both on the field and in attributes", "GNR2308");
                    else field.initializer = initial->second;
                }
            }
            for (const auto& name : attributes) {
                if (
                    std::any_of(
                        declaration.fields.begin(),
                        declaration.fields.end(),
                        [&](const auto& field) {
                            return field.name == name;
                        }
                    )
                ) {
                    continue;
                }

                const bool lifecycle_nullable =
                    (timestamps &&
                     (name == created || name == updated)) ||
                    (soft_deletes &&
                     name == "deleted_at");

                declaration.fields.push_back(
                    FieldSyntax{
                        declaration.origin,
                        name,
                        TypeSyntax{
                            cast_type(name),
                            {},
                            lifecycle_nullable || (defaults.contains(name) && v.syntax_.expressions[defaults.at(name)].literal_type == "null"),
                            declaration.origin
                        },
                        false, defaults.contains(name) ? defaults.at(name) : invalid_id, Visibility::public_,
                        name != primary && !casts.contains(name) && !lifecycle_nullable
                    }
                );
            }
        }
    }
    for (std::size_t d = 0; d < v.syntax_.declarations.size(); ++d) index_relationships(d);
    if (!diagnostics.empty()) return;
    for (std::size_t d = 0; d < v.syntax_.declarations.size(); ++d) {
        auto& declaration = v.syntax_.declarations[d]; auto& resolved = v.declarations_[d]; current_module = declaration.module; current_owner = resolved.symbol;
        for (const auto& field : declaration.fields) {
            const auto field_type = resolve(field.type);
            if (error_type(field_type)) report(field.origin,"Error values belong to locals, parameters and catch clauses rather than declaration fields", "GNR2380");
            if (type(field_type).name == "PendingMail")
                report(field.origin,"Pending mail is obtained through Mail.to and cannot be a declaration field", "GNR2360");
            if (declaration.kind == DeclarationKind::job && !field.injection && !job_payload_type(field_type))
                report(field.origin,"Job payload fields require serializable data with a reconstruction codec", "GNR2340");
            if (contains_service(field_type) && !field.injection)
                report(field.origin,"Application services are injected fields; store their data explicitly");
            if (contains_service(field_type) && declaration.kind == DeclarationKind::model)
                report(field.origin,"Application services cannot be stored in model fields");
            if (contains_auth_api(field_type)) report(field.origin,"Authentication APIs cannot be declaration fields");
            if (contains_session(field_type) || contains_identity(field_type))
                report(field.origin, "Request context types cannot be declaration fields; store their data explicitly");
            if (resolve(field.type) == type_id("void")) report(field.origin,"Fields cannot have type void");
            if (!valid_identifier(field.name)) report(field.origin,"Field name is not a valid native identifier");

            const auto id = symbol({field.injection ? ResolvedSymbolKind::injection : ResolvedSymbolKind::field, field.name, field.name, resolve(field.type), current_owner,
                declaration.kind == DeclarationKind::event || declaration.kind == DeclarationKind::mail || declaration.kind == DeclarationKind::notification || declaration.kind == DeclarationKind::job, false, field.visibility});
            if (!members.emplace(std::to_string(current_owner) + ":" + field.name, id).second) report(field.origin, "Duplicate field '" + field.name + "'");
            resolved.fields.push_back(id);
        }
        for (std::size_t r = 0; r < declaration.relationships.size(); ++r) {
            const auto& relation = declaration.relationships[r];
            auto& resolved_relation = resolved.relationships[r];
            const auto cpp = "gungnir::" + relationship_type(relation.kind) + "<" +
                type(resolved_relation.related).cpp_name +
                (resolved_relation.through == invalid_id ? "" : "," + type(resolved_relation.through).cpp_name) + ">";
            std::vector<TypeId> arguments{resolved_relation.related};
            if (resolved_relation.through != invalid_id) arguments.push_back(resolved_relation.through);
            const auto relation_type = intern(relationship_type(relation.kind), cpp, arguments);
            const auto field = symbol({ResolvedSymbolKind::field, relation.name, relation.name,
                relation_type, current_owner});
            resolved_relation.field = field;
            if (!valid_identifier(relation.name) ||
                !members.emplace(std::to_string(current_owner) + ":" + relation.name, field).second)
                report(relation.origin, "Relationship conflicts with a model member: " + relation.name, "GNR2310");
        }
        for (const auto& method : declaration.methods) {
            if (!valid_identifier(method.name)) report(method.origin,"Method name conflicts with a reserved native identifier");
            ResolvedSymbol callable{ResolvedSymbolKind::callable, method.name, method.name, resolve(method.result), current_owner, true, method.asynchronous, method.visibility};
            bool seen_default = false;
            for (const auto& parameter : method.parameters) {
                if (resolve(parameter.type) == type_id("void")) report(parameter.origin,"Parameters cannot have type void");
                callable.parameters.push_back(resolve(parameter.type)); callable.parameter_names.push_back(parameter.name); callable.defaults.push_back(parameter.default_value);
                if (seen_default && parameter.default_value == invalid_id) report(parameter.origin, "Required parameters must precede default parameters");
                seen_default |= parameter.default_value != invalid_id;
            }
            auto id = symbol(std::move(callable));
            if (!members.emplace(std::to_string(current_owner) + ":" + method.name, id).second) report(method.origin, "Duplicate method '" + method.name + "'");
            resolved.methods.push_back({id});
            if (declaration.kind == DeclarationKind::function) { declarations[std::to_string(current_module) + ":" + declaration.name] = id; v.symbols_[id].cpp_name = v.symbols_[current_owner].cpp_name; }
        }
    }
    current_owner = invalid_id;
    for (const auto& callable : options.native_callables) {
        ResolvedSymbol value{ResolvedSymbolKind::builtin, callable.name, callable.cpp_name, resolve({callable.result}), invalid_id, true, callable.asynchronous};
        for (const auto& parameter : callable.parameters) { value.parameters.push_back(resolve({parameter.type})); value.parameter_names.push_back(parameter.name); value.defaults.push_back(parameter.optional ? invalid_id - 1 : invalid_id); }
        const auto id = symbol(std::move(value));
        if (callable.owner.empty()) declarations.emplace("native:" + callable.name, id);
    }
}


} // namespace gungnir::language
