#pragma once

// Internal to the compatibility transpiler. Not installed.

#include <gungnir/language/transpiler.hpp>
#include <algorithm>
#include <functional>
#include <array>
#include <concepts>
#include <iterator>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include <gungnir/language/ast.hpp>
#include <gungnir/language/async_lowering.hpp>
#include <gungnir/language/controller_lowering.hpp>
#include <gungnir/language/lexer.hpp>
#include <gungnir/language/middleware_lowering.hpp>
#include <gungnir/language/migration_lowering.hpp>
#include <gungnir/language/model_lowering.hpp>
#include <gungnir/language/parser.hpp>
#include <gungnir/language/semantic.hpp>
#include <gungnir/language/type_system.hpp>
#include <gungnir/language/validation_lowering.hpp>
#include <gungnir/language/view_lowering.hpp>

namespace gungnir::language {

namespace transpiler_internal {

std::string escape_line_file(std::string value);

std::string framework_base(FrameworkBaseKind kind, std::string_view name);
void check_declaration_nesting(const ParseResult& parsed, const std::vector<const Token*>& significant, const std::function<void(const Token&, std::string)>& unsupported);
void append_framework_edits(const ParseResult& parsed, std::vector<SourceEdit>& edits);
void lower_list_literals(ParseResult& parsed, const std::vector<Token>& tokens, const std::string& source_name, std::vector<SourceEdit>& edits);
void declare_for_initializers_in(
    const std::vector<Token>& tokens,
    std::vector<SourceEdit>& edits,
    const std::vector<MethodStatement>& statements,
    std::unordered_set<std::string> visible
);
void declare_for_initializers(const ParseResult& parsed, const std::vector<Token>& tokens, std::vector<SourceEdit>& edits);

// Results of the source lowerers, in the order they run.
struct Lowerings {
    ModelLoweringResult model;
    ControllerLoweringResult controller;
    AsyncLoweringResult async;
    ViewLoweringResult view;
    MiddlewareLoweringResult middleware;
    MigrationLoweringResult migration;
    ValidationLoweringResult validation;
};

Lowerings run_lowerers(
    std::string_view source,
    ParseResult& parsed,
    const std::vector<Token>& tokens,
    const std::string& source_name
);
void append_lowering_edits(std::vector<SourceEdit>& edits, Lowerings& lowerings);

} // namespace transpiler_internal

using namespace transpiler_internal;

} // namespace gungnir::language
