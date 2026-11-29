#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include <gungnir/language/ast.hpp>
#include <gungnir/language/diagnostic.hpp>
#include <gungnir/language/token.hpp>

namespace gungnir::language {

struct ParseResult {
    Program program;
    std::vector<Diagnostic> diagnostics;
};

class Parser {
public:
    Parser(std::vector<Token> tokens, std::string source_name);

    [[nodiscard]] ParseResult parse();

private:
    [[nodiscard]] std::optional<std::size_t> next_significant(
        std::size_t index
    ) const;

    [[nodiscard]] std::optional<std::size_t> previous_significant(
        std::size_t index
    ) const;

    [[nodiscard]] std::optional<std::size_t> matching_symbol(
        std::size_t opening,
        std::string_view open,
        std::string_view close
    ) const;

    [[nodiscard]] bool statement_start(std::size_t index) const;
    [[nodiscard]] bool declared(const std::string& name) const;
    [[nodiscard]] bool declared_here(const std::string& name) const;
    [[nodiscard]] std::vector<MethodParameter> parse_parameters(
        std::size_t opening, std::size_t closing
    ) const;
    [[nodiscard]] std::vector<MethodStatement> parse_method_body(
        std::size_t opening, std::size_t closing
    );
    [[nodiscard]] Expression parse_expression(
        std::size_t first, std::size_t last
    );

    void declare(std::string name);
    void parse_framework_declaration(std::size_t index);
    void parse_route_declaration(std::size_t index);
    void parse_framework_methods(
        const std::string& class_name,
        FrameworkBaseKind kind,
        std::size_t body_open,
        std::size_t body_close
    );
    void parse_framework_members(
        const std::string& class_name,
        FrameworkBaseKind kind,
        std::size_t body_open,
        std::size_t body_close
    );
    void parse_model_members(
        const std::string& class_name,
        std::size_t body_open,
        std::size_t body_close
    );
    bool parse_model_configuration(const std::string& class_name, std::size_t body_close, std::size_t& cursor, const std::optional<ModelConfigurationKind>& configuration);
    bool parse_model_id(const std::string& class_name, std::size_t body_close, std::size_t& cursor, std::unordered_set<std::string>& field_names);
    struct RelationshipMethod {
        std::size_t factory;
        std::size_t method_close;
        ModelRelationshipKind kind;
    };
    std::optional<RelationshipMethod> relationship_method(
        std::size_t cursor,
        std::size_t body_close
    ) const;
    bool string_arguments(
        std::size_t open,
        std::size_t close,
        std::vector<std::string>& arguments
    ) const;
    bool parse_model_relationship(const std::string& class_name, std::size_t body_close, std::size_t& cursor, std::unordered_set<std::string>& relationship_names);
    void parse_controller_members(
        const std::string& class_name,
        std::size_t body_open,
        std::size_t body_close
    );
    void register_explicit_declaration(std::size_t index);
    void add_duplicate_diagnostic(const Token& token, const std::string& name);

    std::vector<Token> tokens_;
    std::string source_name_;
    std::vector<std::unordered_set<std::string>> scopes_;
    std::unordered_set<std::string> framework_names_;
    ParseResult result_;
};

} // namespace gungnir::language
