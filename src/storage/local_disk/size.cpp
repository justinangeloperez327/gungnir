#include "internal.hpp"

namespace gungnir::storage {

std::uintmax_t LocalDisk::size(
    std::string_view path
) const {
    return size(
        path,
        CancellationToken{}
    );
}

std::uintmax_t LocalDisk::size(
    std::string_view path,
    const CancellationToken& cancellation
) const {
    cancellation.throw_if_cancelled();

    const auto relative =
        validate_relative(path);

    if (is_root_path(relative)) {
        throw NotFound{
            std::string{path}
        };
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

    auto file =
        open_regular_checked(
            resolve(path),
            root_final,
            GENERIC_READ
        );

    if (!file) {
        throw NotFound{
            std::string{path}
        };
    }

    LARGE_INTEGER size{};

    if (
        !GetFileSizeEx(
            file->get(),
            &size
        )
    ) {
        throw Error{
            windows_error(
                "Unable to inspect storage object size",
                GetLastError()
            )
        };
    }

    cancellation.throw_if_cancelled();

    return static_cast<
        std::uintmax_t
    >(size.QuadPart);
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
        throw NotFound{
            std::string{path}
        };
    }

    auto file =
        open_regular(
            parent->directory.get(),
            parent->name
        );

    if (!file) {
        throw NotFound{
            std::string{path}
        };
    }

    struct stat info{};

    if (
        ::fstat(
            file->get(),
            &info
        ) != 0
    ) {
        throw Error{
            "Unable to inspect storage object size: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    cancellation.throw_if_cancelled();

    return static_cast<
        std::uintmax_t
    >(info.st_size);
#endif
}


} // namespace gungnir::storage
