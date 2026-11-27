#include "internal.hpp"

namespace gungnir::storage {

bool LocalDisk::copy(
    std::string_view from,
    std::string_view to
) {
    return copy(
        from,
        to,
        CancellationToken{}
    );
}

bool LocalDisk::copy(
    std::string_view from,
    std::string_view to,
    const CancellationToken& cancellation
) {
    cancellation.throw_if_cancelled();

    auto contents =
        get(
            from,
            cancellation
        );

    if (!contents) {
        return false;
    }

    put(
        std::string{to},
        std::move(*contents),
        cancellation
    );

    return true;
}


} // namespace gungnir::storage
