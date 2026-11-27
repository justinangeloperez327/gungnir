#include "internal.hpp"

namespace gungnir::storage {

std::size_t LocalDisk::cleanup_abandoned(
    std::chrono::seconds older_than
) {
    if (
        older_than <=
        std::chrono::seconds::zero()
    ) {
        throw std::invalid_argument(
            "Storage temporary cleanup age must be greater than zero"
        );
    }

    // Verify that the configured root still refers to the filesystem
    // object pinned when this LocalDisk instance was constructed.
    static_cast<void>(
        open_root(
            root_,
            root_identity_a_,
            root_identity_b_
        )
    );

    const auto cutoff =
        std::filesystem::
            file_time_type::
            clock::now() -
        older_than;

    std::size_t removed = 0;

    std::error_code error;

    std::filesystem::
        recursive_directory_iterator
        iterator{
            root_,
            std::filesystem::
                directory_options::
                    skip_permission_denied,
            error
        };

    if (error) {
        throw Error{
            filesystem_error(
                "Unable to enumerate storage temporary objects",
                error
            )
        };
    }

    const auto end =
        std::filesystem::
            recursive_directory_iterator{};

    while (iterator != end) {
        const auto entry =
            *iterator;

        error.clear();

        const auto status =
            entry.symlink_status(
                error
            );

        if (error) {
            iterator.increment(
                error
            );

            if (error) {
                throw Error{
                    filesystem_error(
                        "Unable to enumerate storage temporary objects",
                        error
                    )
                };
            }

            continue;
        }

        if (
            std::filesystem::
                is_symlink(
                    status
                )
        ) {
            if (
                std::filesystem::
                    is_directory(
                        status
                    )
            ) {
                iterator
                    .disable_recursion_pending();
            }

            iterator.increment(
                error
            );

            if (error) {
                throw Error{
                    filesystem_error(
                        "Unable to enumerate storage temporary objects",
                        error
                    )
                };
            }

            continue;
        }

        const auto name =
            entry.path()
                .filename()
                .string();

        if (
            std::filesystem::
                is_regular_file(
                    status
                ) &&
            is_temporary_artifact(
                name
            )
        ) {
            error.clear();

            const auto modified =
                entry.last_write_time(
                    error
                );

            if (
                !error &&
                modified <= cutoff
            ) {
                const auto relative =
                    entry.path()
                        .lexically_relative(
                            root_
                        )
                        .generic_string();

                try {
                    if (remove(relative)) {
                        ++removed;
                    }
                } catch (
                    const InvalidPath&
                ) {
                    // A concurrent replacement is treated as a skipped
                    // candidate rather than following the replacement.
                }
            }
        }

        iterator.increment(
            error
        );

        if (error) {
            throw Error{
                filesystem_error(
                    "Unable to enumerate storage temporary objects",
                    error
                )
            };
        }
    }

    return removed;
}


} // namespace gungnir::storage
