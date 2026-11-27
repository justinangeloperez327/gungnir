#include "internal.hpp"

namespace gungnir::storage {

void LocalDisk::atomic_put(
    const std::filesystem::path& target,
    std::string_view original_path,
    std::string_view contents,
    const CancellationToken& cancellation
) const {
    cancellation.throw_if_cancelled();

    const auto relative =
        validate_relative(
            original_path
        );

    if (is_root_path(relative)) {
        throw InvalidPath{
            std::string{
                original_path
            }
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

    auto parent =
        open_directory_checked(
            target.parent_path(),
            root_final,
            FILE_LIST_DIRECTORY |
                FILE_READ_ATTRIBUTES |
                FILE_TRAVERSE |
                FILE_ADD_FILE
        );

    const auto parent_final =
        normalized_native_path(
            final_path(
                parent.get()
            )
        );

    const auto temp_name =
        temporary_name(
            target.filename()
                .string()
        );

    const auto temporary =
        target.parent_path() /
        temp_name;

    const auto handle =
        CreateFileW(
            temporary.c_str(),
            GENERIC_WRITE |
                DELETE |
                FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ |
                FILE_SHARE_WRITE |
                FILE_SHARE_DELETE,
            nullptr,
            CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL |
                FILE_ATTRIBUTE_TEMPORARY |
                FILE_FLAG_OPEN_REPARSE_POINT,
            nullptr
        );

    if (
        handle ==
        INVALID_HANDLE_VALUE
    ) {
        throw Error{
            windows_error(
                "Unable to create temporary storage object",
                GetLastError()
            )
        };
    }

    NativeFile output{
        handle
    };

    try {
        reject_reparse(
            output.get(),
            temporary.generic_string()
        );

        const auto actual =
            normalized_native_path(
                final_path(
                    output.get()
                )
            );

        const auto actual_parent =
            normalized_native_path(
                std::filesystem::path{
                    actual
                }.parent_path()
                    .wstring()
            );

        if (
            !native_path_within(
                root_final,
                actual
            ) ||
            actual_parent !=
                parent_final
        ) {
            mark_delete(
                output.get()
            );

            throw InvalidPath{
                std::string{
                    original_path
                }
            };
        }

        write_all(
            output,
            contents,
            cancellation
        );

        cancellation.throw_if_cancelled();

        rename_handle(
            output.get(),
            parent.get(),
            target.filename()
                .wstring(),
            true
        );

        flush_directory_best_effort(
            parent.get()
        );
    } catch (...) {
        try {
            mark_delete(
                output.get()
            );
        } catch (...) {
        }

        throw;
    }
#else
    // The POSIX path resolves the destination through directory handles
    // from `relative`; `target` is only needed by the Windows path.
    static_cast<void>(target);
    auto parent =
        open_parent(
            open_root(
                root_,
                root_identity_a_,
                root_identity_b_
            ),
            relative,
            true
        );

    if (!parent) {
        throw InvalidPath{
            std::string{
                original_path
            }
        };
    }

    std::optional<std::string>
        temporary;

    NativeFile output;

    for (
        int attempt = 0;
        attempt < 32;
        ++attempt
    ) {
        const auto candidate =
            temporary_name(
                parent->name
            );

        try {
            output =
                create_exclusive_at(
                    parent->directory.get(),
                    candidate
                );

            temporary =
                candidate;

            break;
        } catch (const Error&) {
            if (attempt == 31) {
                throw;
            }
        }
    }

    if (
        !temporary ||
        !output
    ) {
        throw Error{
            "Unable to allocate temporary storage object: " +
            std::string{
                original_path
            }
        };
    }

    try {
        write_all(
            output,
            contents,
            cancellation
        );

        output.close();

        cancellation.throw_if_cancelled();

        if (
            ::renameat(
                parent->directory.get(),
                temporary->c_str(),
                parent->directory.get(),
                parent->name.c_str()
            ) != 0
        ) {
            throw Error{
                "Unable to replace storage object atomically: " +
                std::error_code{
                    errno,
                    std::generic_category()
                }.message()
            };
        }

        sync_directory(
            parent->directory.get()
        );

        temporary.reset();
    } catch (...) {
        if (temporary) {
            static_cast<void>(
                ::unlinkat(
                    parent->directory.get(),
                    temporary->c_str(),
                    0
                )
            );
        }

        throw;
    }
#endif
}

void LocalDisk::put(
    std::string path,
    std::string contents
) {
    put(
        std::move(path),
        std::move(contents),
        CancellationToken{}
    );
}

void LocalDisk::put(
    std::string path,
    std::string contents,
    const CancellationToken& cancellation
) {
#ifdef _WIN32
    const auto target =
        prepare_destination(path);
#else
    const auto relative =
        validate_relative(path);

    if (is_root_path(relative)) {
        throw InvalidPath{
            path
        };
    }

    const auto target =
        root_ / relative;
#endif

    atomic_put(
        target,
        path,
        contents,
        cancellation
    );
}


} // namespace gungnir::storage
