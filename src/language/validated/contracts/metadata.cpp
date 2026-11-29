#include "../internal.hpp"

namespace gungnir::language {

// Declaration metadata: allowed names, duplicates and value types.
auto ValidationEngine::contracts_metadata(std::size_t d) -> void {
    const auto& declaration = v.syntax_.declarations[d];
    std::unordered_set<std::string> metadata_names;

    for (const auto& metadata : declaration.metadata) {
        contracts_metadata_entry(d, metadata, metadata_names);
    }
}

// Checks one metadata entry. `metadata_names` collects names to report duplicates.
auto ValidationEngine::contracts_metadata_entry(
    std::size_t d,
    const MetadataSyntax& metadata,
    std::unordered_set<std::string>& metadata_names
) -> void {
    const auto& declaration = v.syntax_.declarations[d];
    if (declaration.kind == DeclarationKind::listener && metadata.name == "priority") {
        if (!metadata_names.insert(metadata.name).second) report(metadata.origin,"Duplicate listener priority", "GNR2308");
        if (std::any_of(declaration.fields.begin(),declaration.fields.end(),[](const auto& field){return field.name == "priority";}) || std::any_of(declaration.methods.begin(),declaration.methods.end(),[](const auto& method){return method.name == "priority";})) report(metadata.origin,"Listener priority metadata conflicts with a member", "GNR2308");
        const auto priority = integer_constant(metadata.value);
        if (!priority || *priority < std::numeric_limits<int>::min() || *priority > std::numeric_limits<int>::max()) report(metadata.origin,"Listener priority requires an integer literal in the native int range", "GNR2308");
        expression(metadata.value); return;
    }

    if (
        declaration.kind != DeclarationKind::model ||
        !model_metadata_names.contains(metadata.name)
    ) {
        report(
            metadata.origin,
            "Unknown framework metadata '" +
                metadata.name + "'",
            "GNR2308"
        );
        return;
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

    if (!check_model_metadata_value(metadata, expr)) {
        return;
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

// Shape of a model metadata value (lists, perPage, attributes, casts, ...).
// Returns false when the entry is malformed and further checks must stop.
auto ValidationEngine::check_model_metadata_value(
    const MetadataSyntax& metadata,
    const SyntaxExpression& expr
) -> bool {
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
            return false;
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
            return false;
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

    return true;
}

} // namespace gungnir::language
