#pragma once

// Internal to the parser; split across the translation units in this
// directory. Not installed.

#include <gungnir/language/parser.hpp>

#include <optional>
#include <functional>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace gungnir::language {

namespace parser_internal {

std::optional<FrameworkBaseKind> framework_kind(
    const std::string& lexeme
);

std::optional<ModelConfigurationKind> model_configuration_kind(
    std::string_view lexeme
);

std::optional<RouteMethodKind> route_method_kind(
    std::string_view lexeme
);

std::optional<ModelRelationshipKind> model_relationship_kind(
    std::string_view lexeme
);

bool relationship_requires_through(ModelRelationshipKind kind);

bool scalar_type(std::string_view lexeme);

std::string unquote(std::string_view value);

SourceSpan token_span(const Token& token);

std::string declaration_name(
    FrameworkBaseKind kind
);

} // namespace parser_internal

using namespace parser_internal;


} // namespace gungnir::language

