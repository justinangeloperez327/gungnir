#include "internal.hpp"

namespace gungnir::language {

ValidationEngine::ValidationEngine(SyntaxProject syntax, const CompilerOptions& compiler_options)
    : options(compiler_options) {
    v.syntax_ = std::move(syntax); v.expressions_.resize(v.syntax_.expressions.size());
    v.bindings_.resize(v.syntax_.statements.size(), invalid_id); v.declarations_.resize(v.syntax_.declarations.size());
    builtin_types();
}

auto ValidationEngine::report(const Origin& origin, std::string message, std::string code, std::string hint) -> void {
    Diagnostic diagnostic{
        DiagnosticLevel::error,
        {origin.file, origin.line, origin.column},
        std::move(message),
        std::move(code),
        std::move(hint)
    };
    if (!origin.file.empty()) {
        diagnostic.span.begin_offset = origin.begin;
        diagnostic.span.end_offset =
            origin.end > origin.begin ? origin.end : origin.begin + 1;
        diagnostic.span.valid = true;
    }
    diagnostics.push_back(std::move(diagnostic));
}

auto ValidationEngine::intern(std::string name, std::string cpp, std::vector<TypeId> arguments, bool optional) -> TypeId {
    std::string key = name;
    for (auto id : arguments) key += ":" + std::to_string(id);
    if (optional) key += "?";
    if (auto found = type_names.find(key); found != type_names.end()) return found->second;
    const auto id = v.types_.size(); type_names.emplace(std::move(key), id); v.types_.push_back({std::move(name), std::move(cpp), std::move(arguments), optional}); return id;
}

auto ValidationEngine::sequence(std::string name, TypeId element) -> TypeId {
    return intern(name, (name == "Query" ? "gungnir::orm::Query<" : name == "Collection" ? "gungnir::orm::Collection<" : name == "Page" ? "gungnir::orm::Page<" : "std::vector<") + type(element).cpp_name + ">", {element});
}

auto ValidationEngine::appended(const DeclarationSyntax& declaration, std::string_view name) const -> bool {
    for (const auto& metadata : declaration.metadata)
        if (metadata.name == "appends")
            for (auto id : v.syntax_.expressions[metadata.value].operands)
                if (v.syntax_.expressions[id].text == name) return true;
    return false;
}

auto ValidationEngine::valid_identifier(std::string_view name) const -> bool {
    if (name.empty() || !(std::isalpha(static_cast<unsigned char>(name.front())) || name.front() == '_')) return false;
    for (auto c : name) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) return false;
    static const std::unordered_set<std::string> reserved{"alignas","alignof","and","asm","auto","bitand","bitor","bool","case","catch","char","class","compl","concept","const","consteval","constexpr","constinit","continue","co_await","co_return","co_yield","decltype","default","delete","do","double","else","enum","explicit","export","extern","false","float","for","friend","goto","if","inline","int","long","mutable","namespace","new","noexcept","not","nullptr","operator","or","private","protected","public","register","requires","return","short","signed","sizeof","static","struct","switch","template","this","thread_local","throw","true","try","typedef","typeid","typename","union","unsigned","using","virtual","void","volatile","while","xor"};
    return !reserved.contains(std::string{name}) && !name.starts_with("gnr_");
}

auto ValidationEngine::declaration_dependencies() -> void {
    std::vector<unsigned> state(v.syntax_.declarations.size());
    std::function<void(std::size_t)> visit = [&](std::size_t d) {
        if (state[d] == 2) return;
        if (state[d] == 1) { report(v.syntax_.declarations[d].origin,"Circular declaration value dependency", "GNR2217"); return; }
        state[d] = 1;
        const auto& declaration = v.syntax_.declarations[d];
        for (auto field : v.declarations_[d].fields) { const auto owner = owner_of(v.symbols_[field].type); if (owner != invalid_id) visit(declaration_ids.at(owner)); }
        if (declaration.kind == DeclarationKind::listener || declaration.kind == DeclarationKind::notification || declaration.kind == DeclarationKind::policy) for (const auto& method : v.declarations_[d].methods) for (auto parameter : v.symbols_[method.symbol].parameters) { const auto owner = owner_of(parameter); if (owner != invalid_id && owner != v.declarations_[d].symbol) visit(declaration_ids.at(owner)); }
        state[d] = 2; v.declaration_order_.push_back(d);
    };
    for (auto module : v.module_order_) for (auto d : v.syntax_.modules[module].declarations) visit(d);
}

auto ValidationEngine::bodies() -> void {
    // Resolve contextual notification result types before other callables.
    std::vector<std::pair<std::size_t,std::size_t>> work;
    for (std::size_t d = 0; d < v.syntax_.declarations.size(); ++d) for (std::size_t m = 0; m < v.syntax_.declarations[d].methods.size(); ++m) work.emplace_back(d,m);
    std::stable_sort(work.begin(),work.end(),[&](auto a,auto b){return (v.syntax_.declarations[a.first].methods[a.second].result.name == "inferred") > (v.syntax_.declarations[b.first].methods[b.second].result.name == "inferred");});
    for (auto [d,m] : work) {
        const auto method = v.syntax_.declarations[d].methods[m];
        const_model_accessor = v.syntax_.declarations[d].kind == DeclarationKind::model && appended(v.syntax_.declarations[d], method.name);
        auto& resolved = v.declarations_[d].methods[m]; current_module = v.syntax_.declarations[d].module; current_owner = v.declarations_[d].symbol;
        scopes.clear(); narrowed.clear(); scopes.emplace_back(); async_context = method.asynchronous; loops = 0; return_type = v.symbols_[resolved.symbol].type; returned.clear();
        for (std::size_t p = 0; p < method.parameters.size(); ++p) {
            const auto& parameter = method.parameters[p]; const auto parameter_type = v.symbols_[resolved.symbol].parameters[p];
            if (parameter.default_value != invalid_id) { const auto& expression_node = v.syntax_.expressions[parameter.default_value]; if (expression_node.kind != SyntaxExpressionKind::literal) report(parameter.origin,"Default arguments currently require literal constants"); if (!assignable(parameter_type,expression(parameter.default_value,parameter_type))) report(parameter.origin,"Default argument type mismatch"); }
            const auto owner = owner_of(parameter_type);
            // Public Response actions own their model arguments by value.
            // Allow CRUD on that copy without a redundant ORM lookup.
            const bool action_model = v.syntax_.declarations[d].kind == DeclarationKind::controller &&
                method.visibility == Visibility::public_ && return_type == type_id("Response") &&
                !type(parameter_type).optional && owner != invalid_id &&
                v.syntax_.declarations[declaration_ids.at(owner)].kind == DeclarationKind::model;
            const auto id = symbol({ResolvedSymbolKind::parameter,parameter.name,parameter.name,parameter_type,resolved.symbol,!action_model}); resolved.parameters.push_back(id); bind(parameter.name,id,parameter.origin);
        }
        statements(method.body); resolved.all_paths_return = block_flow(method.body).terminates_path();
        if (return_type == type_id("inferred")) {
            auto inferred = returned.empty() ? type_id("void") : returned.front();
            for (std::size_t i = 1; i < returned.size(); ++i) {
                const auto common = common_type(inferred, returned[i]);
                if (!common) {
                    report(method.origin,"Inferred returns have incompatible types");
                    inferred = type_id("Value");
                    break;
                }
                inferred = *common;
            }
            v.symbols_[resolved.symbol].type = inferred;
            return_type = inferred;
        }
        if (return_type != type_id("void") && !resolved.all_paths_return) report(method.origin,"Callable may finish without returning a value", "GNR2215");
    }
    const_model_accessor = false;
    for (std::size_t d = 0; d < v.syntax_.declarations.size(); ++d) {
        current_module = v.syntax_.declarations[d].module; current_owner = v.declarations_[d].symbol; scopes.clear(); scopes.emplace_back(); async_context = false; loops = 0; contracts(d);
        const auto& declaration = v.syntax_.declarations[d];
        for (std::size_t f = 0; f < declaration.fields.size(); ++f) {
            const auto& field = declaration.fields[f];
            if (field.initializer == invalid_id) continue;
            const auto target = v.symbols_[v.declarations_[d].fields[f]].type;
            const auto actual = expression(field.initializer,target);
            bool metadata_default = false;
            for (const auto& metadata : declaration.metadata)
                if (metadata.name == "attributes") {
                    const auto& values = v.syntax_.expressions[metadata.value];
                    metadata_default |= std::find(values.argument_names.begin(),values.argument_names.end(),field.name) != values.argument_names.end();
                }
            bool cast_default = metadata_default && type(target).name == "bool" && (type(actual).name == "int" || type(actual).name == "uint64");
            if (metadata_default && type(target).name == "uint64" && type(actual).name == "int") {
                const auto number = integer_constant(field.initializer);
                if (number && *number >= 0) cast_default = true;
                else report(field.origin,"Unsigned model defaults require a nonnegative integer", "GNR2308");
            }
            if (metadata_default && type(target).name == "Decimal" && type(actual).name == "string") {
                try { static_cast<void>(model::Decimal{v.syntax_.expressions[field.initializer].text}); cast_default = true; }
                catch (const std::invalid_argument&) { report(field.origin,"Invalid decimal default", "GNR2308"); }
            }
            if (!assignable(target,actual) && !cast_default) report(field.origin,"Field initializer type mismatch");
        }
    }
    for (std::size_t d = 0; d < v.syntax_.declarations.size(); ++d) {
        const auto& declaration = v.syntax_.declarations[d];
        if (v.syntax_.modules[declaration.module].name != "routes.console" || declaration.name != "schedule") continue;
        if (declaration.kind != DeclarationKind::function || declaration.methods.size() != 1) { report(declaration.origin,"routes.console schedule must be a function", "GNR2340"); continue; }
        const auto& method = declaration.methods[0]; const auto& resolved = v.symbols_[v.declarations_[d].methods[0].symbol];
        if (resolved.type != type_id("void") || method.asynchronous || resolved.parameters != std::vector<TypeId>{type_id("Scheduler")} || method.parameters[0].default_value != invalid_id)
            report(declaration.origin,"Use function void schedule(Scheduler schedule) in routes/console.gnr", "GNR2340");
    }
    for (std::size_t i = 0; i < v.expressions_.size(); ++i) if (v.syntax_.expressions[i].kind == SyntaxExpressionKind::call && v.expressions_[i].symbol != invalid_id && v.symbols_[v.expressions_[i].symbol].asynchronous && !awaited_calls.contains(i)) report(v.syntax_.expressions[i].origin,"Async calls require await", "GNR2216");
    // Every reachable expression must have a resolved type. Unreachable
    // syntax is still checked, rather than being smuggled into codegen.
    for (std::size_t i = 0; i < v.expressions_.size(); ++i) if (v.expressions_[i].type == invalid_id) report(v.syntax_.expressions[i].origin,"Expression was not resolved", "GNR2299");
}

auto ValidationEngine::run() -> ValidationResult {
    index(); if (diagnostics.empty()) declaration_dependencies(); if (diagnostics.empty()) routing_contracts(); if (diagnostics.empty()) bodies();
    if (!diagnostics.empty()) return {std::nullopt,std::move(diagnostics)};
    v.statement_termination_.reserve(v.syntax_.statements.size());
    for (std::size_t id = 0; id < v.syntax_.statements.size(); ++id) v.statement_termination_.push_back(statement_flow(id).terminates_path());
    return {std::move(v),{}};
}


namespace validated_internal {

std::string namespace_name(std::string_view module) {
    std::string out = "::gnr";
    for (char c : module) out += c == '.' ? "::" : std::string{c};
    return module.empty() ? "" : "::gnr::" + out.substr(5);
}

std::string snake(std::string value) {
    std::string result;
    for (const auto c : value) { if (c >= 'A' && c <= 'Z') { result += '_'; result += static_cast<char>(c + 32); } else result += c; }
    return result;
}


} // namespace validated_internal

} // namespace gungnir::language
