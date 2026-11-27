#include "internal.hpp"

namespace gungnir::storage {

std::optional<std::string>
LocalDisk::get(
    std::string_view path
) const {
    return get(
        path,
        CancellationToken{}
    );
}

std::optional<std::string>
LocalDisk::get(
    std::string_view path,
    const CancellationToken& cancellation
) const {
    cancellation.throw_if_cancelled();

    const auto relative =
        validate_relative(path);

    if (is_root_path(relative)) {
        return std::nullopt;
    }

#ifdef _WIN32
    const auto root_handle =
        open_root(
            root_,
            root_identity_a_,
            root_identity_b_
        );

    const auto root_final =
        normalized_native_path(
            final_path(
                root_handle.get()
            )
        );

    const auto target =
        resolve(path);

    auto file =
        open_regular_checked(
            target,
            root_final,
            GENERIC_READ
        );

    if (!file) {
        return std::nullopt;
    }

    return read_all(
        *file,
        cancellation
    );
#else
    auto parent =
        open_parent(
            open_root(
                root_,
                root_identity_a_,
                root_identity_b_
            ),
            relative,
            false
        );

    if (!parent) {
        return std::nullopt;
    }

    auto file =
        open_regular(
            parent->directory.get(),
            parent->name
        );

    if (!file) {
        return std::nullopt;
    }

    return read_all(
        *file,
        cancellation
    );
#endif
}


} // namespace gungnir::storage
