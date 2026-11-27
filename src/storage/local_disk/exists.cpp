#include "internal.hpp"

namespace gungnir::storage {

bool LocalDisk::exists(
    std::string_view path
) const {
    return exists(
        path,
        CancellationToken{}
    );
}

bool LocalDisk::exists(
    std::string_view path,
    const CancellationToken& cancellation
) const {
    cancellation.throw_if_cancelled();

    const auto relative =
        validate_relative(path);

    if (is_root_path(relative)) {
        return false;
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

    const auto file =
        open_regular_checked(
            target,
            root_final,
            GENERIC_READ
        );

    cancellation.throw_if_cancelled();

    return file.has_value();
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
        return false;
    }

    const auto file =
        open_regular(
            parent->directory.get(),
            parent->name
        );

    cancellation.throw_if_cancelled();

    return file.has_value();
#endif
}


} // namespace gungnir::storage
