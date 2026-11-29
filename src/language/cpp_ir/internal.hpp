#pragma once

// Internal to the C++ IR lowering; split across the translation units in
// this directory. Not installed.

#include <gungnir/language/cpp_ir.hpp>
#include "../model_naming.hpp"
#include <gungnir/language/compiler.hpp>
#include <gungnir/language/spec.hpp>
#include <algorithm>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace gungnir::language {
namespace cpp_ir_internal {
std::string quote(std::string_view value);
class CppIrLoweringRenderer {
    const ValidatedProject& p;
    const SyntaxProject& s;
    bool lines, async = false;
    TypeId return_type = invalid_id;
    std::ostringstream out;
    std::unordered_set<SymbolId> captured;
    std::unordered_set<SymbolId> model_fields;
    std::string type(TypeId id) const { return p.types().at(id).cpp_name; }
    const ResolvedSymbol& symbol(SymbolId id) const { return p.symbols().at(id); }
    bool appended(const DeclarationSyntax& declaration, std::string_view name) const;
    std::string tracked_update(SyntaxId target, std::string operation);
    std::string access(SymbolId id, bool raw = false) const { const auto& v = symbol(id); std::string name = captured.contains(id) ? "gnr_capture_" + std::to_string(id) : v.cpp_name; if (!raw && !captured.contains(id) && model_fields.contains(id)) name += ".get()"; return name; }
    std::string convert(std::string value, TypeId target, TypeId source) const;
    std::string expr(SyntaxId id, bool raw = false, bool optional_storage = false);
    std::string stmt(SyntaxId id);

    std::string iteration_range(SyntaxId id);

    static CppIrExpressionKind ir_expression_kind(
        SyntaxExpressionKind kind
    );

    static CppIrSource ir_source(const Origin& origin);

    CppIrId lower_expression(
        CppIrProject& ir,
        SyntaxId id,
        bool raw = false
    );

    CppIrId lower_conversion(
        CppIrProject& ir,
        SyntaxId id,
        TypeId target
    );

    CppIrId lower_statement(
        CppIrProject& ir,
        SyntaxId id
    );

    void lower_functions(CppIrProject& ir);

    void lower_routes(CppIrProject& ir);
    std::string result(const CallableSyntax& method, const CallableResolution& resolved) const { auto value = type(symbol(resolved.symbol).type); return method.asynchronous ? "gungnir::Task<" + value + ">" : value; }
    std::string params(const CallableSyntax& method,const CallableResolution& resolved,bool defaults = false);
    std::string ns(std::size_t module) const { std::string name = s.modules[module].name; std::string value = "gnr"; for (char c : name) value += c == '.' ? "::" : std::string{c}; return name.empty() ? "" : "gnr::" + value.substr(3); }
    void open(std::size_t module) { if (!ns(module).empty()) out << "namespace " << ns(module) << " {\n"; }
    void close(std::size_t module) { if (!ns(module).empty()) out << "}\n"; }
    void origin(const Origin& origin) { if (lines) out << "#line " << origin.line << ' ' << quote(origin.file) << '\n'; }
public:
    CppIrLoweringRenderer(const ValidatedProject& project,bool emit_lines) : p(project),s(project.syntax()),lines(emit_lines) { for (std::size_t d = 0; d < s.declarations.size(); ++d) if (s.declarations[d].kind == DeclarationKind::model) for (auto f : p.declarations()[d].fields) model_fields.insert(f); }
    void lower_structural_functions(CppIrProject& ir);
    std::string wrap_module(
        std::size_t module,
        std::string code
    ) const;

    std::string origin_prefix(
        const Origin& value
    ) const;

    CppIrDeclaration forward_declaration(
        std::size_t id
    );

    CppIrDeclaration class_declaration(
        std::size_t id
    );
    void emit_class_head(std::ostringstream& block, std::size_t id);
    void emit_class_fields(std::ostringstream& block, std::size_t id);
    void emit_class_relations(std::ostringstream& block, std::size_t id);
    void emit_class_constructors(std::ostringstream& block, std::size_t id);
    void emit_class_services(std::ostringstream& block, std::size_t id);
    void emit_class_metadata(std::ostringstream& block, std::size_t id);
    void emit_class_methods(std::ostringstream& block, std::size_t id);
    void emit_listener_members(std::ostringstream& block, std::size_t id);
    void emit_policy_members(std::ostringstream& block, std::size_t id);
    void emit_notification_members(std::ostringstream& block, std::size_t id);
    void emit_mail_members(std::ostringstream& block, std::size_t id);
    void emit_job_members(std::ostringstream& block, std::size_t id);

    CppIrDeclaration model_metadata(
        std::size_t id
    );

    std::vector<CppIrDeclaration> declarations();

};
} // namespace cpp_ir_internal

using namespace cpp_ir_internal;

} // namespace gungnir::language
