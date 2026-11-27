#include "internal.hpp"

namespace gungnir::storage {

 // namespace

LocalDisk::LocalDisk(
    std::filesystem::path root
) {
    if (root.empty()) {
        throw InvalidPath{
            root.generic_string()
        };
    }

    std::error_code error;

    auto absolute =
        std::filesystem::absolute(
            std::move(root),
            error
        );

    if (error) {
        throw Error{
            filesystem_error(
                "Unable to resolve storage root",
                error
            )
        };
    }

    const auto initial_status =
        std::filesystem::symlink_status(
            absolute,
            error
        );

    if (
        !error &&
        std::filesystem::is_symlink(
            initial_status
        )
    ) {
        throw InvalidPath{
            absolute.generic_string()
        };
    }

    error.clear();

    std::filesystem::create_directories(
        absolute,
        error
    );

    if (error) {
        throw Error{
            filesystem_error(
                "Unable to create storage root",
                error
            )
        };
    }

    root_ =
        std::filesystem::weakly_canonical(
            absolute,
            error
        );

    if (error) {
        throw Error{
            filesystem_error(
                "Unable to canonicalize storage root",
                error
            )
        };
    }

#ifdef _WIN32
    const auto handle =
        CreateFileW(
            root_.c_str(),
            FILE_LIST_DIRECTORY |
                FILE_READ_ATTRIBUTES |
                FILE_TRAVERSE,
            FILE_SHARE_READ |
                FILE_SHARE_WRITE |
                FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS |
                FILE_FLAG_OPEN_REPARSE_POINT,
            nullptr
        );

    if (
        handle ==
        INVALID_HANDLE_VALUE
    ) {
        throw Error{
            windows_error(
                "Unable to pin storage root",
                GetLastError()
            )
        };
    }

    NativeFile pinned{
        handle
    };

    reject_reparse(
        pinned.get(),
        root_.generic_string()
    );

    const auto info =
        file_information(
            pinned.get(),
            "Unable to inspect storage root"
        );

    root_identity_a_ =
        static_cast<std::uint64_t>(
            info.dwVolumeSerialNumber
        );

    root_identity_b_ =
        file_index(info);
#else
    const auto descriptor =
        ::open(
            root_.c_str(),
            directory_flags()
        );

    if (descriptor < 0) {
        throw Error{
            "Unable to pin storage root: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    NativeFile pinned{
        descriptor
    };

    struct stat info{};

    if (
        ::fstat(
            pinned.get(),
            &info
        ) != 0
    ) {
        throw Error{
            "Unable to inspect storage root: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    root_identity_a_ =
        static_cast<std::uint64_t>(
            info.st_dev
        );

    root_identity_b_ =
        static_cast<std::uint64_t>(
            info.st_ino
        );
#endif
}

const std::filesystem::path&
LocalDisk::root() const noexcept {
    return root_;
}

std::filesystem::path
LocalDisk::validate_relative(
    std::string_view value
) const {
    if (
        value.find('\0') !=
        std::string_view::npos
    ) {
        throw InvalidPath{
            std::string{value}
        };
    }

    const std::filesystem::path
        input{
            std::string{value}
        };

    if (
        input.is_absolute() ||
        input.has_root_name() ||
        input.has_root_directory()
    ) {
        throw InvalidPath{
            std::string{value}
        };
    }

    for (
        const auto& part :
        input
    ) {
        if (part == "..") {
            throw InvalidPath{
                std::string{value}
            };
        }
    }

    return input.lexically_normal();
}

void LocalDisk::reject_symlinks(
    const std::filesystem::path& relative
) const {
    auto current = root_;

    for (
        const auto& part :
        relative
    ) {
        if (
            part.empty() ||
            part == "."
        ) {
            continue;
        }

        current /= part;

        std::error_code error;

        const auto status =
            std::filesystem::symlink_status(
                current,
                error
            );

        if (error) {
            if (
                error ==
                std::errc::
                    no_such_file_or_directory
            ) {
                continue;
            }

            throw Error{
                filesystem_error(
                    "Unable to inspect storage path",
                    error
                )
            };
        }

        if (
            std::filesystem::is_symlink(
                status
            )
        ) {
            throw InvalidPath{
                relative.generic_string()
            };
        }
    }
}

std::filesystem::path
LocalDisk::resolve(
    std::string_view value
) const {
    const auto relative =
        validate_relative(value);

    reject_symlinks(relative);

    std::error_code error;

    const auto candidate =
        std::filesystem::weakly_canonical(
            root_ / relative,
            error
        );

    if (error) {
        throw Error{
            filesystem_error(
                "Unable to resolve storage path",
                error
            )
        };
    }

    if (
        !is_within(
            root_,
            candidate
        )
    ) {
        throw InvalidPath{
            std::string{value}
        };
    }

    return candidate;
}

std::filesystem::path
LocalDisk::prepare_destination(
    std::string_view value
) const {
    const auto relative =
        validate_relative(value);

    if (is_root_path(relative)) {
        throw InvalidPath{
            std::string{value}
        };
    }

    reject_symlinks(relative);

    const auto candidate =
        root_ / relative;

    const auto parent =
        candidate.parent_path();

    if (!parent.empty()) {
        std::error_code error;

        std::filesystem::create_directories(
            parent,
            error
        );

        if (error) {
            throw Error{
                filesystem_error(
                    "Unable to create storage directory",
                    error
                )
            };
        }
    }

    reject_symlinks(relative);

    std::error_code error;

    const auto canonical =
        std::filesystem::weakly_canonical(
            candidate,
            error
        );

    if (error) {
        throw Error{
            filesystem_error(
                "Unable to resolve storage destination",
                error
            )
        };
    }

    if (
        !is_within(
            root_,
            canonical
        )
    ) {
        throw InvalidPath{
            std::string{value}
        };
    }

    const auto status =
        std::filesystem::symlink_status(
            canonical,
            error
        );

    if (
        !error &&
        std::filesystem::is_symlink(
            status
        )
    ) {
        throw InvalidPath{
            std::string{value}
        };
    }

    return canonical;
}


} // namespace gungnir::storage
