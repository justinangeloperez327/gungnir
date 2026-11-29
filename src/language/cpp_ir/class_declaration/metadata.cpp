#include "../internal.hpp"

namespace gungnir::language {

// Model metadata members: table, connection, casts, visibility, ...
auto CppIrLoweringRenderer::emit_class_metadata(std::ostringstream& block, std::size_t id) -> void {
    const auto& declaration = s.declarations[id];
    for (const auto& metadata :
         declaration.metadata) {
        const auto& value =
            s.expressions[metadata.value];

        if (metadata.name == "attributes" || metadata.name == "appends") continue;
        if (
            metadata.name == "table" ||
            metadata.name == "connection"
        ) {
            block
                << "inline static constexpr "
                   "gungnir::"
                << (
                    metadata.name == "table"
                        ? "Table"
                        : "Connection"
                )
                << ' '
                << metadata.name
                << '{'
                << quote(value.text)
                << "};\n";
        } else if (
            metadata.name == "fillable"
        ) {
            block
                << "inline static constexpr auto "
                   "fillable = gungnir::Fillable{";

            for (
                std::size_t i = 0;
                i < value.operands.size();
                ++i
            ) {
                if (i) {
                    block << ',';
                }

                block << quote(
                    s.expressions[
                        value.operands[i]
                    ].text
                );
            }

            block << "};\n";
        } else if (
            metadata.name == "hidden" || metadata.name == "visible" || metadata.name == "guarded" ||
            metadata.name == "with" || metadata.name == "withCount" || metadata.name == "touches"
        ) {
            block
                << "inline static constexpr "
                   "std::array<std::string_view,"
                << value.operands.size()
                << "> "
                << (metadata.name == "with" ? "default_with" : metadata.name == "withCount" ? "default_with_count" : metadata.name)
                << "{";

            for (auto expression_id :
                 value.operands) {
                block << quote(
                    s.expressions[
                        expression_id
                    ].text
                ) << ',';
            }

            block << "};\n";
        } else if (
            metadata.name == "primaryKey" || metadata.name == "createdAt" || metadata.name == "updatedAt" || metadata.name == "dateFormat"
        ) {
            block
                << "inline static constexpr "
                   "std::string_view " << metadata.name << " = "
                << quote(value.text)
                << ";\n";
        } else if (
            metadata.name == "softDeletes"
        ) {
            if (value.text == "true") {
                block
                    << "inline static constexpr "
                       "gungnir::SoftDeletes "
                       "soft_deletes{};\n";
            }
        } else if (
            metadata.name == "casts"
        ) {
            block
                << "inline static constexpr "
                   "std::array<std::pair<"
                   "std::string_view,"
                   "std::string_view>,"
                << value.operands.size()
                << "> casts{{";

            for (
                std::size_t i = 0;
                i < value.operands.size();
                ++i
            ) {
                block
                    << '{'
                    << quote(
                        value.argument_names[i]
                    )
                    << ','
                    << quote(
                        s.expressions[
                            value.operands[i]
                        ].text
                    )
                    << "},";
            }

            block << "}};\n";
        } else {
            block
                << "inline static constexpr auto "
                << metadata.name
                << " = "
                << expr(metadata.value)
                << ";\n";
        }
    }
}

} // namespace gungnir::language
