#include "internal.hpp"

namespace gungnir::storage {

bool LocalDisk::remove(
    std::string_view path
) {
    return remove(
        path,
        CancellationToken{}
    );
}

bool LocalDisk::remove(
    std::string_view path,
    const CancellationToken& cancellation
) {
    cancellation.throw_if_cancelled();

    const auto relative =
        validate_relative(path);

    if (is_root_path(relative)) {
        throw InvalidPath{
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

    const auto target =
        resolve(path);

    auto file =
        open_regular_checked(
            target,
            root_final,
            DELETE
        );

    if (!file) {
        return false;
    }

    auto parent =
        open_directory_checked(
            target.parent_path(),
            root_final
        );

    cancellation.throw_if_cancelled();

    mark_delete(
        file->get()
    );

    flush_directory_best_effort(
        parent.get()
    );

    return true;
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

    struct stat info{};

    if (
        ::fstatat(
            parent->directory.get(),
            parent->name.c_str(),
            &info,
            AT_SYMLINK_NOFOLLOW
        ) != 0
    ) {
        if (errno == ENOENT) {
            return false;
        }

        throw Error{
            "Unable to inspect storage object: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    if (S_ISLNK(info.st_mode)) {
        throw InvalidPath{
            std::string{path}
        };
    }

    if (!S_ISREG(info.st_mode)) {
        return false;
    }

    cancellation.throw_if_cancelled();

    if (
        ::unlinkat(
            parent->directory.get(),
            parent->name.c_str(),
            0
        ) != 0
    ) {
        if (errno == ENOENT) {
            return false;
        }

        throw Error{
            "Unable to remove storage object: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    sync_directory(
        parent->directory.get()
    );

    return true;
#endif
}


} // namespace gungnir::storage
