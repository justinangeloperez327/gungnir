#include "internal.hpp"

namespace gungnir::storage {

bool LocalDisk::move(
    std::string_view from,
    std::string_view to
) {
    return move(
        from,
        to,
        CancellationToken{}
    );
}

bool LocalDisk::move(
    std::string_view from,
    std::string_view to,
    const CancellationToken& cancellation
) {
    cancellation.throw_if_cancelled();

    const auto source_relative =
        validate_relative(from);

    const auto destination_relative =
        validate_relative(to);

    if (
        is_root_path(
            source_relative
        ) ||
        is_root_path(
            destination_relative
        )
    ) {
        throw InvalidPath{
            is_root_path(source_relative)
                ? std::string{from}
                : std::string{to}
        };
    }

#ifdef _WIN32
    const auto destination =
        prepare_destination(to);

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

    auto source =
        open_regular_checked(
            resolve(from),
            root_final,
            DELETE
        );

    if (!source) {
        return false;
    }

    auto destination_parent =
        open_directory_checked(
            destination.parent_path(),
            root_final,
            FILE_LIST_DIRECTORY |
                FILE_READ_ATTRIBUTES |
                FILE_TRAVERSE |
                FILE_ADD_FILE
        );

    cancellation.throw_if_cancelled();

    rename_handle(
        source->get(),
        destination_parent.get(),
        destination.filename()
            .wstring(),
        true
    );

    flush_directory_best_effort(
        destination_parent.get()
    );

    return true;
#else
    auto source_parent =
        open_parent(
            open_root(
                root_,
                root_identity_a_,
                root_identity_b_
            ),
            source_relative,
            false
        );

    if (!source_parent) {
        return false;
    }

    struct stat info{};

    if (
        ::fstatat(
            source_parent
                ->directory
                .get(),
            source_parent
                ->name
                .c_str(),
            &info,
            AT_SYMLINK_NOFOLLOW
        ) != 0
    ) {
        if (errno == ENOENT) {
            return false;
        }

        throw Error{
            "Unable to inspect storage source: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    if (S_ISLNK(info.st_mode)) {
        throw InvalidPath{
            std::string{from}
        };
    }

    if (!S_ISREG(info.st_mode)) {
        return false;
    }

    auto destination_parent =
        open_parent(
            open_root(
                root_,
                root_identity_a_,
                root_identity_b_
            ),
            destination_relative,
            true
        );

    if (!destination_parent) {
        throw InvalidPath{
            std::string{to}
        };
    }

    cancellation.throw_if_cancelled();

    if (
        ::renameat(
            source_parent
                ->directory
                .get(),
            source_parent
                ->name
                .c_str(),
            destination_parent
                ->directory
                .get(),
            destination_parent
                ->name
                .c_str()
        ) != 0
    ) {
        throw Error{
            "Unable to move storage object: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    sync_directory(
        destination_parent
            ->directory
            .get()
    );

    sync_directory(
        source_parent
            ->directory
            .get()
    );

    return true;
#endif
}


} // namespace gungnir::storage
