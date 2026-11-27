#pragma once

// Internal to the program validator; split across the translation
// units in this directory. Not installed.

#include <gungnir/language/compiler.hpp>
#include <gungnir/model/decimal.hpp>
#include <gungnir/validation/definition.hpp>
#include <algorithm>
#include <charconv>
#include <limits>
#include <gungnir/scheduler/cron.hpp>
#include <cctype>
#include <functional>
#include <regex>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace gungnir::language {
namespace validated_internal {
std::string namespace_name(std::string_view module);
std::string snake(std::string value);
} // namespace validated_internal

using namespace validated_internal;
inline std::optional<std::string_view> model_cast_type(std::string_view cast) {
    if (cast == "bool" || cast == "boolean") return "bool";
    if (cast == "int" || cast == "integer" || cast == "int64") return "int";
    if (cast == "uint64") return "uint64";
    if (cast == "double" || cast == "float" || cast == "real") return "double";
    if (cast == "decimal") return "Decimal";
    if (cast == "json" || cast == "array" || cast == "object") return "Json";
    if (cast == "string" || cast == "date" || cast == "datetime") return "string";
    return std::nullopt;
}

class ValidationEngine {
public:
    ValidatedProject v;
    std::vector<Diagnostic> diagnostics;
    const CompilerOptions& options;
    std::unordered_map<std::string, TypeId> type_names;
    std::unordered_map<std::string, SymbolId> declarations;
    std::unordered_map<std::string, SymbolId> members;
    std::unordered_map<std::string, std::size_t> modules;
    std::unordered_map<SymbolId, std::size_t> declaration_ids;
    std::vector<std::unordered_map<std::string, SymbolId>> scopes;
    std::vector<std::unordered_set<SymbolId>*> capture_sets;
    std::vector<SymbolId> capture_starts;
    std::size_t current_module = 0;
    SymbolId current_owner = invalid_id;
    bool const_model_accessor = false;
    bool async_context = false;
    unsigned loops = 0;
    std::vector<SyntaxId> catch_scopes;
    TypeId return_type = invalid_id;
    std::vector<TypeId> returned;
    using NullFacts = std::unordered_set<SymbolId>;
    NullFacts narrowed;
    std::unordered_set<SyntaxId> awaited_calls;
    explicit ValidationEngine(SyntaxProject syntax, const CompilerOptions& compiler_options);
    void report(const Origin& origin, std::string message, std::string code = "GNR2201", std::string hint = {});
    TypeId intern(std::string name, std::string cpp, std::vector<TypeId> arguments = {}, bool optional = false);
    TypeId type_id(std::string_view name) const { auto found = type_names.find(std::string{name}); return found == type_names.end() ? invalid_id : found->second; }
    const ResolvedType& type(TypeId id) const { return v.types_.at(id); }
    TypeId optional(TypeId id) { const auto t = type(id); return t.optional ? id : intern(t.name, "std::optional<" + t.cpp_name + ">", t.arguments, true); }
    TypeId unoptional(TypeId id) { const auto t = type(id); if (!t.optional) return id; return intern(t.name, t.cpp_name.substr(14, t.cpp_name.size() - 15), t.arguments); }
    TypeId sequence(std::string name, TypeId element);
    bool appended(const DeclarationSyntax& declaration, std::string_view name) const;
    bool valid_identifier(std::string_view name) const;
    SymbolId symbol(ResolvedSymbol value) { v.symbols_.push_back(std::move(value)); return v.symbols_.size() - 1; }
    void builtin_types();
    std::string model_import_hint(std::string_view name) const;
    SymbolId visible(std::string name, const Origin& where, bool diagnose = true);
    TypeId resolve(const TypeSyntax& syntax);
    bool numeric(TypeId id) const { const auto& name = type(id).name; return !type(id).optional && (name == "int" || name == "uint64" || name == "double" || name == "decimal"); }
    bool contains_auth_api(TypeId id) const;
    bool contains_service(TypeId id) const;
    bool contains_callable(TypeId id) const;
    bool contains_session(TypeId id) const;
    bool contains_identity(TypeId id) const;
    bool json_compatible(TypeId id);
    bool job_payload_type(TypeId id);
    bool assignable(TypeId target, TypeId source);
    std::optional<TypeId> common_type(TypeId left, TypeId right);
    void bind(std::string name, SymbolId id, const Origin& origin);
    SymbolId owner_of(TypeId id);
    SymbolId member(TypeId receiver, std::string name, const Origin& origin, bool diagnose = true);
    SymbolId builtin(std::string name, std::string cpp, TypeId result, std::vector<TypeId> parameters = {}, bool async = false);
    static std::string relationship_type(const std::string& kind);
    std::string primary_key(std::size_t declaration) const;
    static std::string foreign_key(const DeclarationSyntax& declaration, const std::string& key);
    TypeId relationship_key_type(std::size_t declaration, const std::string& key, const Origin& origin);
    void relationship_foreign_key(std::size_t declaration, const std::string& key,
                                  TypeId value_type, const Origin& origin);
    void index_relationships(std::size_t d);
    void index();
    TypeId expression(SyntaxId id, std::optional<TypeId> expected = {});
    bool immutable_value(SyntaxId id) const;
    void writable(SyntaxId id, bool invalidate_narrowing = true);
    std::optional<long long> integer_constant(SyntaxId id) const;
    bool background_declaration(TypeId id, DeclarationKind kind);
    void schedule_action(SyntaxId id);
    TypeId lambda(SyntaxId id, std::optional<TypeId> expected);
    void validation_definitions(SyntaxId id, bool registry);
    void validation_predicate(SyntaxId id);
    TypeId call(SyntaxId id, std::optional<TypeId> expected);
    struct FlowResult {
        bool falls_through{true};
        bool returns{false};
        bool throws{false};
        bool breaks{false};
        bool continues{false};

        [[nodiscard]] bool terminates_path() const noexcept {
            return !falls_through;
        }
    };
    bool error_type(TypeId id) const;

    FlowResult statement_flow(SyntaxId id) const;

    FlowResult block_flow(const std::vector<SyntaxId>& body) const;

    static NullFacts common_facts(NullFacts left, const NullFacts& right);

    void refine_condition(SyntaxId id, bool truth);

    SymbolId existing_binding(const std::string& name) const;

    void expression_writes(SyntaxId id, const std::unordered_set<std::string>& shadowed, NullFacts& writes) const;

    void statement_writes(const std::vector<SyntaxId>& body, NullFacts& writes,
                          std::unordered_set<std::string> shadowed = {}) const;

    void invalidate_facts(const NullFacts& writes);
    void statements(const std::vector<SyntaxId>& body);
    void contracts(std::size_t d);

    void declaration_dependencies();
    void mark_route_expression(SyntaxId id);
    std::string route_reference(SyntaxId id) const;
    SymbolId route_type(std::string name, const Origin& origin, DeclarationKind kind);
    std::string route_string(SyntaxId id);
    static std::string route_path(std::string prefix, std::string path);
    void routing_contracts();
    void bodies();
    ValidationResult run();
};

} // namespace gungnir::language
