#include "../internal.hpp"

namespace gungnir::language {

// Migration schema builders: Table, Column and definitions.
auto ValidationEngine::call_schema_method(CallSite& site, const ResolvedType& t) -> std::optional<TypeId> {
    auto& callable_id = site.callable_id;
    auto& receiver = site.receiver;
    auto& name = site.name;
    const auto arity = [&](std::size_t low, std::size_t high) { call_arity(site, low, high); };
    const auto finish_builtin = [&](TypeId result, std::string cpp, std::vector<std::optional<TypeId>> contexts = {}) { return finish_builtin_call(site, result, std::move(cpp), std::move(contexts)); };
    if (callable_id == invalid_id && t.name == "Table") {
        if (name == "create" || name == "alter") { arity(2, 2); return finish_builtin(type_id("void"), name, {type_id("string"), intern("Function", "auto", {type_id("Column"), type_id("void")})}); }
        if (name == "drop" || name == "dropIfExists" || name == "rename") { arity(name == "rename" ? 2 : 1, name == "rename" ? 2 : 1); return finish_builtin(type_id("void"), snake(name)); }
    }
    if (callable_id == invalid_id && t.name == "Column") {
        static const std::unordered_set<std::string> columns{"id","string","text","integer","tinyInteger","smallInteger","mediumInteger","bigInteger","boolean","decimal","float","double","json","uuid","date","time","datetime","timestamp","timestampTz","binary","foreignId","softDeletes"};
        static const std::unordered_set<std::string> commands{"timestamps","timestampsTz","dropTimestamps","dropSoftDeletes","drop","rename","dropColumn","dropIndex","dropForeign","dropUnique","renameIndex"};
        if (columns.contains(name)) { arity(name == "id" || name == "softDeletes" ? 0 : 1, name == "decimal" ? 3 : name == "string" ? 2 : 1); return finish_builtin(type_id("ColumnDefinition"), name == "datetime" ? "date_time" : name == "float" ? "floating" : name == "double" ? "double_precision" : snake(name)); }
        if (commands.contains(name)) { arity(name.starts_with("timestamps") || name == "dropTimestamps" ? 0 : 1, name == "rename" || name == "renameIndex" ? 2 : 1); return finish_builtin(type_id("void"), name == "dropColumn" ? "drop" : snake(name)); }
        if (name == "index" || name == "unique" || name == "primary" || name == "foreign") { arity(1, 2); return finish_builtin(type_id(name == "foreign" ? "ForeignKeyDefinition" : "IndexDefinition"), name); }
    }
    if (callable_id == invalid_id && (t.name == "ColumnDefinition" || t.name == "IndexDefinition" || t.name == "ForeignKeyDefinition")) {
        static const std::unordered_set<std::string> modifiers{"nullable","defaultValue","unique","index","primary","unsigned","references","on","onDelete","onUpdate","cascadeOnDelete","cascadeOnUpdate","restrictOnDelete","nullOnDelete"};
        if (modifiers.contains(name)) { arity(0, 1); return finish_builtin(unoptional(receiver), snake(name)); }
    }
    return std::nullopt;
}

} // namespace gungnir::language
