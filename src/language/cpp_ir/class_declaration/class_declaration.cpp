#include "../internal.hpp"

namespace gungnir::language {

// Renders the C++ class for declaration `id`. Each section is emitted by
// a helper in this directory, in the order the members must appear.
auto CppIrLoweringRenderer::class_declaration(
    std::size_t id
) -> CppIrDeclaration {
    const auto& declaration = s.declarations[id];
    const auto module = declaration.module;
    std::ostringstream block;

    emit_class_head(block, id);

    emit_class_fields(block, id);

    block << "public:\n";

    emit_class_relations(block, id);

    emit_class_constructors(block, id);

    emit_class_services(block, id);

    emit_class_metadata(block, id);

    emit_class_methods(block, id);

    block << "public:\n";

    emit_listener_members(block, id);

    emit_policy_members(block, id);

    emit_notification_members(block, id);

    emit_mail_members(block, id);

    emit_job_members(block, id);

    block << "};\n";

    return CppIrDeclaration{
        CppIrDeclarationKind::class_definition,
        s.modules[module].name,
        declaration.name,
        wrap_module(module, block.str())
    };
}


} // namespace gungnir::language
