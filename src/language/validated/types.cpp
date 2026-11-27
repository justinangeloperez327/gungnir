#include "internal.hpp"

namespace gungnir::language {

auto ValidationEngine::builtin_types() -> void {
    for (const auto& [name, cpp] : std::vector<std::pair<std::string,std::string>>{
        {"void","void"},{"int","gungnir::Int64"},{"uint64","gungnir::UInt64"},{"double","double"},{"decimal","double"},{"Decimal","gungnir::model::Decimal"},{"bool","bool"},{"string","gungnir::String"},
        {"null","std::nullptr_t"},{"Value","gungnir::Json"},{"Json","gungnir::Json"},{"Data","gungnir::Json"},{"Response","gungnir::Response"},{"Request","gungnir::Request"},
        {"Session","std::shared_ptr<gungnir::session::Session>"},{"AuthIdentity","gungnir::auth::Identity"},
        {"Events","gungnir::events::Service"},{"Queue","gungnir::queue::Service"},{"Scheduler","gungnir::scheduler::Service"},{"ScheduledTask","gungnir::scheduler::Entry"},
        {"Mail","gungnir::mail::Service"},{"PendingMail","gungnir::mail::Pending"},{"Notifications","gungnir::notifications::Service"},
        {"Cache","gungnir::cache::Values"},{"CacheLock","gungnir::cache::Lock"},{"Storage","gungnir::storage::Service"},{"StorageDisk","gungnir::storage::FileStore"},
        {"Config","gungnir::config::Service"},{"Logger","gungnir::logging::Service"},{"Telemetry","gungnir::observability::Service"},{"Span","gungnir::observability::Span"},
        {"Validator","gungnir::validation::Engine"},{"ValidationResult","gungnir::validation::Report"},{"UploadedFile","gungnir::http::UploadedFile"},
        {"Authentication","gungnir::language::runtime::Authentication"},{"Password","gungnir::auth::Password"},
        {"Database","gungnir::language::runtime::Database"},
        {"Error","gungnir::errors::Error"},{"HttpError","gungnir::http::HttpException"},
        {"ModelNotFoundError","gungnir::ModelNotFoundError"},{"ValidationError","gungnir::validation::ValidationException"},
        {"AuthenticationError","gungnir::http::AuthenticationException"},{"AuthorizationError","gungnir::http::AuthorizationException"},
        {"DatabaseError","gungnir::database::Error"},
        {"Route","gungnir::Route"},{"Next","gungnir::Next"},{"Decision","gungnir::auth::Decision"},{"Table","gungnir::migration::Table"},{"Column","gungnir::migration::Column"},
        {"ColumnDefinition","gungnir::migration::ColumnDefinition"},{"IndexDefinition","gungnir::migration::IndexDefinition"},{"ForeignKeyDefinition","gungnir::migration::ForeignKeyDefinition"},
        {"Callable","auto"},{"inferred","auto"}}) intern(name, cpp);
    declarations.emplace("native:auth", symbol({ResolvedSymbolKind::builtin,"auth",
        "gungnir::language::runtime::authentication_api",type_id("Authentication"),invalid_id,true}));
    declarations.emplace("native:database", symbol({ResolvedSymbolKind::builtin,"database",
        "gungnir::language::runtime::database_api",type_id("Database"),invalid_id,true}));
    for (const auto& native : options.native_types) {
        if (type_id(native.name) != invalid_id) report({}, "Native type conflicts with a prelude type: " + native.name);
        else intern(native.name, native.cpp_name);
    }
}

auto ValidationEngine::model_import_hint(std::string_view name) const -> std::string {
    const DeclarationSyntax* candidate = nullptr;
    for (const auto& declaration : v.syntax_.declarations) {
        if (declaration.kind != DeclarationKind::model || declaration.name != name || declaration.module == current_module) continue;
        if (candidate) return {};
        candidate = &declaration;
    }
    if (!candidate) return {};
    const auto& module = v.syntax_.modules[candidate->module].name;
    for (const auto& import : v.syntax_.modules[current_module].imports)
        if (import.module == module && !import.alias.empty())
            return "Use '" + import.alias + "::" + std::string{name} + "' for this aliased model import.";
    return "Add 'import " + module + ";' at the top of this file.";
}

auto ValidationEngine::visible(std::string name, const Origin& where, bool diagnose) -> SymbolId {
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) if (const auto found = it->find(name); found != it->end()) {
        if (!capture_sets.empty()) capture_sets.back()->insert(found->second);
        return found->second;
    }
    const auto own = declarations.find(std::to_string(current_module) + ":" + name);
    if (own != declarations.end()) return own->second;
    const auto split = name.find("::");
    if (split != std::string::npos) {
        const auto alias = name.substr(0, split);
        for (const auto& import : v.syntax_.modules[current_module].imports)
            if (import.alias == alias && modules.contains(import.module)) {
                const auto found = declarations.find(std::to_string(modules.at(import.module)) + ":" + name.substr(split + 2));
                if (found != declarations.end()) return found->second;
            }
    }
    SymbolId selected = invalid_id;
    for (const auto& import : v.syntax_.modules[current_module].imports) {
        if (!import.alias.empty() || !modules.contains(import.module)) continue;
        const auto found = declarations.find(std::to_string(modules.at(import.module)) + ":" + name);
        if (found == declarations.end()) continue;
        if (selected != invalid_id && selected != found->second) { if (diagnose) report(where, "Ambiguous imported name '" + name + "'", "GNR2105"); return invalid_id; }
        selected = found->second;
    }
    if (selected != invalid_id) return selected;
    if (current_owner != invalid_id) {
        const auto found = members.find(std::to_string(current_owner) + ":" + name);
        if (found != members.end()) {
            const auto member_id = found->second;
            if (!capture_sets.empty()) {
                // Instance methods need a receiver; arrows capture values.
                if (v.symbols_[member_id].kind == ResolvedSymbolKind::callable)
                    report(where, "Arrows cannot implicitly capture instance methods; use a mutable local receiver", "GNR2208");
                else capture_sets.back()->insert(member_id);
            }
            return member_id;
        }
    }
    if (const auto found = declarations.find("native:" + name); found != declarations.end()) return found->second;
    if (type_id(name) != invalid_id) {
        const auto id = symbol({ResolvedSymbolKind::builtin, name, type(type_id(name)).cpp_name, type_id(name)});
        declarations.emplace("native:" + name, id); return id;
    }
    if (diagnose) report(where, "Unknown name '" + name + "'", "GNR2202", model_import_hint(name));
    return invalid_id;
}

auto ValidationEngine::resolve(const TypeSyntax& syntax) -> TypeId {
    std::string name = syntax.name;
    if (name == "Database") { report(syntax.origin,"database is an application API, not a value type", "GNR2370"); return type_id("Value"); }
    if (name == "Route") { report(syntax.origin,"Route is a static API, not a value type", "GNR2320"); return type_id("Value"); }
    if (name == "integer" || name == "int64" || name == "Integer" || name == "Int64") name = "int";
    if (name == "boolean" || name == "Boolean") name = "bool";
    if (name == "String") name = "string";
    if (name == "float" || name == "Double") name = "double";
    if (name == "json" || name == "map") name = "Json";
    if (name == "list") name = "List";
    TypeId value = invalid_id;
    if (name == "List" || name == "Collection" || name == "Query" || name == "Page") {
        if (syntax.arguments.size() != 1) { report(syntax.origin, name + " requires one type argument"); return type_id("Value"); }
        const auto element = resolve(syntax.arguments.front());
        if (name == "Query" || name == "Page") {
            const auto owner = owner_of(element);
            if (type(element).optional || owner == invalid_id || v.syntax_.declarations[declaration_ids.at(owner)].kind != DeclarationKind::model)
                report(syntax.origin, name + " requires a non-optional model type", "GNR2311");
        }
        value = sequence(name, element);
    } else if (name == "Map") {
        if (syntax.arguments.size() != 2 || syntax.arguments[0].name != "string") { report(syntax.origin, "Map requires string keys and one value type"); return type_id("Value"); }
        const auto element = resolve(syntax.arguments[1]); value = intern("Map", "std::unordered_map<gungnir::String," + type(element).cpp_name + ">", {type_id("string"), element});
    } else if (name == "Optional") {
        if (syntax.arguments.size() != 1) { report(syntax.origin, "Optional requires one type argument"); return type_id("Value"); }
        value = optional(resolve(syntax.arguments[0]));
    } else {
        value = type_id(name);
        if (value == invalid_id) { auto id = visible(name, syntax.origin, false); if (id != invalid_id) value = v.symbols_[id].type; }
        if (value == invalid_id) { report(syntax.origin, "Unknown type '" + name + "'", "GNR2203", model_import_hint(name)); value = type_id("Value"); }
        if (!syntax.arguments.empty()) report(syntax.origin, "This type does not accept type arguments: " + name);
    }
    if ((syntax.optional || !syntax.arguments.empty()) &&
        (value == type_id("void") || std::any_of(type(value).arguments.begin(), type(value).arguments.end(), [&](auto id) { return id == type_id("void"); })))
        report(syntax.origin, "void cannot be used as an optional or collection element");
    return syntax.optional ? optional(value) : value;
}

auto ValidationEngine::contains_auth_api(TypeId id) const -> bool {
    const auto& value = type(id);
    return value.name == "Authentication" || value.name == "Password" ||
        std::any_of(value.arguments.begin(), value.arguments.end(), [&](auto argument) { return contains_auth_api(argument); });
}

auto ValidationEngine::contains_service(TypeId id) const -> bool {
    const auto& value = type(id);
    return value.name == "Mail" || value.name == "PendingMail" || value.name == "Notifications" || value.name == "Events" || value.name == "Queue" || value.name == "Scheduler" || value.name == "ScheduledTask" || value.name == "Cache" || value.name == "CacheLock" || value.name == "Storage" || value.name == "StorageDisk" || value.name == "Validator" || value.name == "Config" || value.name == "Logger" || value.name == "Telemetry" || value.name == "Span" ||
        std::any_of(value.arguments.begin(), value.arguments.end(), [&](auto argument) { return contains_service(argument); });
}

auto ValidationEngine::contains_callable(TypeId id) const -> bool {
    const auto& value = type(id);
    return value.name == "Callable" || value.name == "Function" ||
        std::any_of(value.arguments.begin(), value.arguments.end(), [&](auto argument) { return contains_callable(argument); });
}

auto ValidationEngine::contains_session(TypeId id) const -> bool {
    const auto& value = type(id);
    return value.name == "Session" || value.name == "UploadedFile" || value.name == "ValidationResult" || std::any_of(value.arguments.begin(), value.arguments.end(), [&](auto argument) { return contains_session(argument); });
}

auto ValidationEngine::contains_identity(TypeId id) const -> bool {
    const auto& value = type(id);
    return value.name == "AuthIdentity" || std::any_of(value.arguments.begin(), value.arguments.end(), [&](auto argument) { return contains_identity(argument); });
}

auto ValidationEngine::json_compatible(TypeId id) -> bool {
    const auto value = type(id);
    static const std::unordered_set<std::string> scalars{
        "null","bool","int","uint64","double","decimal","Decimal","string","Json","Data","Value","AuthIdentity"
    };
    if (scalars.contains(value.name)) return true;
    if ((value.name == "List" || value.name == "Collection") && value.arguments.size() == 1)
        return json_compatible(value.arguments.front());
    if (value.name == "Map" && value.arguments.size() == 2)
        return json_compatible(value.arguments.back());
    const auto owner = owner_of(id);
    if (owner != invalid_id)
        return v.syntax_.declarations[declaration_ids.at(owner)].kind == DeclarationKind::model;
    // Explicit native extensions retain responsibility for their codec.
    return std::any_of(options.native_types.begin(),options.native_types.end(),[&](const auto& native) { return native.name == value.name; });
}

auto ValidationEngine::job_payload_type(TypeId id) -> bool {
    const auto value = type(id);
    if (value.name == "List" && value.arguments.size() == 1) return job_payload_type(value.arguments[0]);
    if (value.name == "Map" && value.arguments.size() == 2) return job_payload_type(value.arguments[1]);
    if (value.name == "Collection") return false;
    return json_compatible(id);
}

auto ValidationEngine::assignable(TypeId target, TypeId source) -> bool {
    if (target == source) return true;
    if (type(target).name == "Value") return json_compatible(source);
    const auto a = type(target), b = type(source);
    if (a.optional) return b.name == "null" || assignable(unoptional(target), b.optional ? unoptional(source) : source);
    if ((a.name == "Json" || a.name == "Data") && b.name != "void" && b.name != "Callable")
        return json_compatible(source);
    if (b.optional) return false;
    if (a.name == "double" && b.name == "int") return true;
    if (a.name == "decimal" && (b.name == "int" || b.name == "uint64")) return true;
    if (a.name == "Decision" && b.name == "bool") return true;
    if (a.name == "List" && b.name == "List" && a.arguments.size() == 1 && b.arguments.size() == 1) return a.arguments[0] == b.arguments[0];
    return false;
}

auto ValidationEngine::common_type(TypeId left, TypeId right) -> std::optional<TypeId> {
    if (left == right) return left;
    const auto a = type(left), b = type(right);

    if (a.name == "null") {
        if (b.name == "null") return left;
        if (b.name == "void" || b.name == "Callable") return std::nullopt;
        return b.optional ? right : optional(right);
    }
    if (b.name == "null") {
        if (a.name == "void" || a.name == "Callable") return std::nullopt;
        return a.optional ? left : optional(left);
    }

    if (a.optional || b.optional) {
        const auto left_base = a.optional ? unoptional(left) : left;
        const auto right_base = b.optional ? unoptional(right) : right;
        const auto base = common_type(left_base, right_base);
        return base ? std::optional<TypeId>{optional(*base)} : std::nullopt;
    }

    if (numeric(left) && numeric(right)) {
        const bool int_double =
            (a.name == "int" && b.name == "double") ||
            (a.name == "double" && b.name == "int");
        if (int_double) return type_id("double");

        const bool integer_decimal =
            ((a.name == "int" || a.name == "uint64") && b.name == "decimal") ||
            ((b.name == "int" || b.name == "uint64") && a.name == "decimal");
        if (integer_decimal) return type_id("decimal");

        // Signed/unsigned, exact/approximate and uint64/double mixing have
        // no implicit common type in the current language contract.
        return std::nullopt;
    }

    if (assignable(left, right)) return left;
    if (assignable(right, left)) return right;
    return std::nullopt;
}

auto ValidationEngine::bind(std::string name, SymbolId id, const Origin& origin) -> void {
    if (!valid_identifier(name)) report(origin,"Binding name conflicts with a reserved native identifier");
    if (!scopes.back().emplace(name, id).second) report(origin, "Duplicate binding '" + name + "'", "GNR2204");
}

auto ValidationEngine::owner_of(TypeId id) -> SymbolId {
    const auto base = unoptional(id);
    for (const auto& [symbol, declaration] : declaration_ids) if (v.symbols_[symbol].type == base) return symbol;
    return invalid_id;
}

auto ValidationEngine::member(TypeId receiver, std::string name, const Origin& origin, bool diagnose) -> SymbolId {
    if (type(receiver).name == "AuthIdentity" && (name == "id" || name == "attributes")) {
        const auto result = name == "id" ? type_id("string") : intern("Map", "std::unordered_map<gungnir::String,gungnir::String>", {type_id("string"),type_id("string")});
        return symbol({ResolvedSymbolKind::field,name,name,result,invalid_id,true});
    }
    const auto owner = owner_of(receiver);
    if (owner != invalid_id) {
        const auto found = members.find(std::to_string(owner) + ":" + name);
        if (found != members.end()) {
            if (owner != current_owner && v.syntax_.declarations[declaration_ids.at(owner)].kind == DeclarationKind::job &&
                (v.symbols_[found->second].kind == ResolvedSymbolKind::injection || v.symbols_[found->second].kind == ResolvedSymbolKind::callable))
                report(origin, "Job services and handlers are available only during worker execution", "GNR2340");
            if (v.symbols_[found->second].visibility != Visibility::public_ && owner != current_owner) report(origin, "Member is not public: " + name, "GNR2205");
            return found->second;
        }
    }
    if (owner != invalid_id && v.syntax_.declarations[declaration_ids.at(owner)].kind == DeclarationKind::model && name.ends_with("_count")) {
        const auto relation = name.substr(0,name.size()-6);
        const auto& declaration = v.syntax_.declarations[declaration_ids.at(owner)];
        if (std::any_of(declaration.relationships.begin(),declaration.relationships.end(),[&](const auto& value){return value.name == relation;}))
            return symbol({ResolvedSymbolKind::field,name,"relation_count(\""+relation+"\")",type_id("int"),owner,true});
    }
    for (const auto& field : options.native_fields) if (type(receiver).name == field.owner && name == field.name) {
        const auto id = symbol({ResolvedSymbolKind::field, name, name, resolve({field.type, {}, false, origin}), owner});
        return id;
    }
    if (type(receiver).name == "Page") {
        const auto& page = type(receiver);
        if (name == "data") return symbol({ResolvedSymbolKind::field, name, name, sequence("Collection", page.arguments[0])});
        static const std::unordered_map<std::string, std::string> fields{
            {"currentPage", "current_page"}, {"perPage", "per_page"},
            {"total", "total"}, {"lastPage", "last_page"}
        };
        if (const auto found = fields.find(name); found != fields.end())
            return symbol({ResolvedSymbolKind::field, name, found->second, type_id("int")});
    }
    if (diagnose) report(origin, "Unknown member '" + name + "' on " + type(receiver).name, "GNR2206");
    return invalid_id;
}

auto ValidationEngine::builtin(std::string name, std::string cpp, TypeId result, std::vector<TypeId> parameters, bool async) -> SymbolId {
    ResolvedSymbol value{ResolvedSymbolKind::builtin, std::move(name), std::move(cpp), result}; value.parameters = std::move(parameters); value.asynchronous = async; return symbol(std::move(value));
}


} // namespace gungnir::language
