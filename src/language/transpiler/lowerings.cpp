#include "internal.hpp"

namespace gungnir::language::transpiler_internal {

// Runs every source lowerer over the parsed program and appends their
// diagnostics to `parsed`, in lowering order.
auto run_lowerers(
    std::string_view source,
    ParseResult& parsed,
    const std::vector<Token>& tokens,
    const std::string& source_name
) -> Lowerings {
    Lowerings result;

    ModelLowerer model_lowerer;
    result.model =
        model_lowerer.lower(source, parsed.program, tokens, source_name);

    ControllerLowerer controller_lowerer;
    result.controller =
        controller_lowerer.lower(source, parsed.program, tokens, source_name);

    AsyncLowerer async_lowerer;
    result.async =
        async_lowerer.lower(tokens, parsed.program, source_name);

    ViewLowerer view_lowerer;
    result.view =
        view_lowerer.lower(source, parsed.program, tokens, source_name);

    MiddlewareLowerer middleware_lowerer;
    result.middleware =
        middleware_lowerer.lower(
            source,
            parsed.program,
            tokens,
            source_name
        );

    MigrationLowerer migration_lowerer;
    result.migration =
        migration_lowerer.lower(
            source,
            parsed.program,
            tokens,
            source_name
        );

    ValidationLowerer validation_lowerer;
    result.validation =
        validation_lowerer.lower(source, tokens, parsed.program, source_name);

    parsed.diagnostics.insert(
        parsed.diagnostics.end(),
        result.model.diagnostics.begin(),
        result.model.diagnostics.end()
    );

    parsed.diagnostics.insert(
        parsed.diagnostics.end(),
        result.controller.diagnostics.begin(),
        result.controller.diagnostics.end()
    );

    parsed.diagnostics.insert(
        parsed.diagnostics.end(),
        result.async.diagnostics.begin(),
        result.async.diagnostics.end()
    );

    parsed.diagnostics.insert(
        parsed.diagnostics.end(),
        result.view.diagnostics.begin(),
        result.view.diagnostics.end()
    );

    parsed.diagnostics.insert(
        parsed.diagnostics.end(),
        result.middleware.diagnostics.begin(),
        result.middleware.diagnostics.end()
    );

    parsed.diagnostics.insert(
        parsed.diagnostics.end(),
        result.migration.diagnostics.begin(),
        result.migration.diagnostics.end()
    );

    parsed.diagnostics.insert(
        parsed.diagnostics.end(),
        result.validation.diagnostics.begin(),
        result.validation.diagnostics.end()
    );

    return result;
}

// Moves every lowerer's source edits into `edits`.
auto append_lowering_edits(std::vector<SourceEdit>& edits, Lowerings& lowerings) -> void {
    edits.insert(
        edits.end(),
        std::make_move_iterator(lowerings.model.edits.begin()),
        std::make_move_iterator(lowerings.model.edits.end())
    );

    edits.insert(
        edits.end(),
        std::make_move_iterator(lowerings.controller.edits.begin()),
        std::make_move_iterator(lowerings.controller.edits.end())
    );

    edits.insert(
        edits.end(),
        std::make_move_iterator(lowerings.async.edits.begin()),
        std::make_move_iterator(lowerings.async.edits.end())
    );

    edits.insert(
        edits.end(),
        std::make_move_iterator(lowerings.view.edits.begin()),
        std::make_move_iterator(lowerings.view.edits.end())
    );

    edits.insert(
        edits.end(),
        std::make_move_iterator(lowerings.middleware.edits.begin()),
        std::make_move_iterator(lowerings.middleware.edits.end())
    );

    edits.insert(
        edits.end(),
        std::make_move_iterator(lowerings.migration.edits.begin()),
        std::make_move_iterator(lowerings.migration.edits.end())
    );

    edits.insert(
        edits.end(),
        std::make_move_iterator(lowerings.validation.edits.begin()),
        std::make_move_iterator(lowerings.validation.edits.end())
    );
}

} // namespace gungnir::language::transpiler_internal
