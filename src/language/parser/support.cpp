#include "internal.hpp"

namespace gungnir::language {

namespace parser_internal {

std::optional<FrameworkBaseKind> framework_kind(
    const std::string& lexeme
) {
    if (lexeme == "model") {
        return FrameworkBaseKind::model;
    }

    if (lexeme == "controller") {
        return FrameworkBaseKind::controller;
    }

    if (lexeme == "migration") {
        return FrameworkBaseKind::migration;
    }

    if (lexeme == "middleware") {
        return FrameworkBaseKind::middleware;
    }

    if (lexeme == "policy") {
        return FrameworkBaseKind::policy;
    }

    if (lexeme == "event") {
        return FrameworkBaseKind::event;
    }

    if (lexeme == "listener") {
        return FrameworkBaseKind::listener;
    }

    if (lexeme == "notification") {
        return FrameworkBaseKind::notification;
    }

    if (lexeme == "mail") {
        return FrameworkBaseKind::mail;
    }

    return std::nullopt;
}

std::optional<ModelConfigurationKind> model_configuration_kind(
    std::string_view lexeme
) {
    if (lexeme == "table") {
        return ModelConfigurationKind::table;
    }

    if (lexeme == "connection") {
        return ModelConfigurationKind::connection;
    }

    if (lexeme == "timestamps") {
        return ModelConfigurationKind::timestamps;
    }

    if (lexeme == "softDeletes") {
        return ModelConfigurationKind::soft_deletes;
    }

    return std::nullopt;
}

std::optional<RouteMethodKind> route_method_kind(
    std::string_view lexeme
) {
    if (lexeme == "get") {
        return RouteMethodKind::get;
    }

    if (lexeme == "post") {
        return RouteMethodKind::post;
    }

    if (lexeme == "put") {
        return RouteMethodKind::put;
    }

    if (lexeme == "patch") {
        return RouteMethodKind::patch;
    }

    if (lexeme == "delete" || lexeme == "remove") {
        return RouteMethodKind::remove;
    }

    if (lexeme == "options") {
        return RouteMethodKind::options;
    }

    if (lexeme == "head") {
        return RouteMethodKind::head;
    }

    return std::nullopt;
}

std::optional<ModelRelationshipKind> model_relationship_kind(
    std::string_view lexeme
) {
    if (lexeme == "hasOne") {
        return ModelRelationshipKind::has_one;
    }

    if (lexeme == "hasMany") {
        return ModelRelationshipKind::has_many;
    }

    if (lexeme == "belongsTo") {
        return ModelRelationshipKind::belongs_to;
    }

    if (lexeme == "belongsToMany") {
        return ModelRelationshipKind::belongs_to_many;
    }

    if (lexeme == "hasOneThrough") {
        return ModelRelationshipKind::has_one_through;
    }

    if (lexeme == "hasManyThrough") {
        return ModelRelationshipKind::has_many_through;
    }

    return std::nullopt;
}

bool relationship_requires_through(ModelRelationshipKind kind) {
    return
        kind == ModelRelationshipKind::has_one_through ||
        kind == ModelRelationshipKind::has_many_through;
}

bool scalar_type(std::string_view lexeme) {
    return
        lexeme == "string" ||
        lexeme == "int" ||
        lexeme == "integer" ||
        lexeme == "int64" ||
        lexeme == "uint64" ||
        lexeme == "bool" ||
        lexeme == "boolean" ||
        lexeme == "float" ||
        lexeme == "double";
}

std::string unquote(std::string_view value) {
    if (
        value.size() >= 2 &&
        (
            (value.front() == '"' && value.back() == '"') ||
            (value.front() == '\'' && value.back() == '\'')
        )
    ) {
        return std::string{value.substr(1, value.size() - 2)};
    }

    return std::string{value};
}

SourceSpan token_span(const Token& token) {
    return SourceSpan{
        token.offset,
        token.offset + token.lexeme.size(),
        token.line,
        token.column
    };
}

std::string declaration_name(
    FrameworkBaseKind kind
) {
    switch (kind) {
    case FrameworkBaseKind::model:
        return "Model";
    case FrameworkBaseKind::controller:
        return "Controller";
    case FrameworkBaseKind::migration:
        return "Migration";
    case FrameworkBaseKind::middleware:
        return "Middleware";
    case FrameworkBaseKind::policy:
        return "Policy";
    case FrameworkBaseKind::event:
        return "Event";
    case FrameworkBaseKind::listener:
        return "Listener";
    case FrameworkBaseKind::notification:
        return "Notification";
    case FrameworkBaseKind::mail:
        return "Mail";
    }

    return "Framework";
}


} // namespace parser_internal

} // namespace gungnir::language
