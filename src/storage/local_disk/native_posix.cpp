#include "internal.hpp"

namespace gungnir::storage {

namespace local_disk_internal {

#if !(defined(_WIN32))

void sync_directory(
    int descriptor
) {
    while (
        ::fsync(
            descriptor
        ) != 0
    ) {
        if (errno == EINTR) {
            continue;
        }

        throw Error{
            "Unable to flush storage directory metadata: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }
}

int directory_flags() noexcept {
    int flags =
        O_RDONLY |
        O_DIRECTORY;

#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif

#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif

    return flags;
}

int file_read_flags() noexcept {
    int flags =
        O_RDONLY;

#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif

#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif

    return flags;
}

NativeFile open_root(
    const std::filesystem::path& root,
    std::uint64_t identity_a,
    std::uint64_t identity_b
) {
    const auto descriptor =
        ::open(
            root.c_str(),
            directory_flags()
        );

    if (descriptor < 0) {
        if (errno == ELOOP) {
            throw InvalidPath{
                root.generic_string()
            };
        }

        throw Error{
            "Unable to open storage root: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    NativeFile result{
        descriptor
    };

    struct stat info{};

    if (
        ::fstat(
            result.get(),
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

    if (
        !S_ISDIR(
            info.st_mode
        ) ||
        static_cast<std::uint64_t>(
            info.st_dev
        ) != identity_a ||
        static_cast<std::uint64_t>(
            info.st_ino
        ) != identity_b
    ) {
        throw InvalidPath{
            root.generic_string()
        };
    }

    return result;
}

std::vector<std::string> components(
    const std::filesystem::path& relative
) {
    std::vector<std::string>
        result;

    for (const auto& part : relative) {
        if (
            part.empty() ||
            part == "."
        ) {
            continue;
        }

        result.push_back(
            part.string()
        );
    }

    return result;
}

std::optional<NativeFile> open_child_directory(
    int parent,
    std::string_view name,
    bool create
) {
    auto open_child =
        [&]() {
            return ::openat(
                parent,
                std::string{name}.c_str(),
                directory_flags()
            );
        };

    auto descriptor =
        open_child();

    if (
        descriptor < 0 &&
        errno == ENOENT &&
        create
    ) {
        bool created = false;

        if (
            ::mkdirat(
                parent,
                std::string{name}.c_str(),
                static_cast<mode_t>(
                    0700
                )
            ) == 0
        ) {
            created = true;
        } else if (errno != EEXIST) {
            throw Error{
                "Unable to create storage directory: " +
                std::error_code{
                    errno,
                    std::generic_category()
                }.message()
            };
        }

        if (created) {
            sync_directory(
                parent
            );
        }

        descriptor =
            open_child();
    }

    if (descriptor < 0) {
        const auto open_error =
            errno;

        if (
            open_error == ELOOP ||
            open_error == ENOTDIR
        ) {
            struct stat entry{};

            if (
                ::fstatat(
                    parent,
                    std::string{name}.c_str(),
                    &entry,
                    AT_SYMLINK_NOFOLLOW
                ) == 0
            ) {
                if (
                    S_ISLNK(entry.st_mode) ||
                    !S_ISDIR(entry.st_mode)
                ) {
                    throw InvalidPath{
                        std::string{name}
                    };
                }
            }
        }

        if (open_error == ENOENT) {
            return std::nullopt;
        }

        if (
            open_error == ELOOP ||
            open_error == ENOTDIR
        ) {
            throw InvalidPath{
                std::string{name}
            };
        }

        throw Error{
            "Unable to open storage directory: " +
            std::error_code{
                open_error,
                std::generic_category()
            }.message()
        };
    }

    NativeFile result{
        descriptor
    };

    struct stat info{};

    if (
        ::fstat(
            result.get(),
            &info
        ) != 0
    ) {
        throw Error{
            "Unable to inspect storage directory: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    if (!S_ISDIR(info.st_mode)) {
        throw InvalidPath{
            std::string{name}
        };
    }

    return result;
}

std::optional<ParentHandle> open_parent(
    NativeFile root,
    const std::filesystem::path& relative,
    bool create
) {
    auto parts =
        components(relative);

    if (parts.empty()) {
        return std::nullopt;
    }

    auto current =
        std::move(root);

    for (
        std::size_t index = 0;
        index + 1 <
            parts.size();
        ++index
    ) {
        auto child =
            open_child_directory(
                current.get(),
                parts[index],
                create
            );

        if (!child) {
            return std::nullopt;
        }

        current =
            std::move(*child);
    }

    return ParentHandle{
        std::move(current),
        std::move(
            parts.back()
        )
    };
}

std::optional<NativeFile> open_directory(
    NativeFile root,
    const std::filesystem::path& relative,
    bool create
) {
    auto parts =
        components(relative);

    auto current =
        std::move(root);

    for (const auto& part : parts) {
        auto child =
            open_child_directory(
                current.get(),
                part,
                create
            );

        if (!child) {
            return std::nullopt;
        }

        current =
            std::move(*child);
    }

    return current;
}

std::optional<NativeFile> open_regular(
    int parent,
    std::string_view name
) {
    const auto descriptor =
        ::openat(
            parent,
            std::string{name}.c_str(),
            file_read_flags()
        );

    if (descriptor < 0) {
        if (
            errno == ENOENT ||
            errno == ENOTDIR
        ) {
            return std::nullopt;
        }

        if (errno == ELOOP) {
            throw InvalidPath{
                std::string{name}
            };
        }

        throw Error{
            "Unable to open storage object: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    NativeFile result{
        descriptor
    };

    struct stat info{};

    if (
        ::fstat(
            result.get(),
            &info
        ) != 0
    ) {
        throw Error{
            "Unable to inspect storage object: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    if (!S_ISREG(info.st_mode)) {
        return std::nullopt;
    }

    return result;
}

NativeFile create_exclusive_at(
    int parent,
    std::string_view name
) {
    int flags =
        O_WRONLY |
        O_CREAT |
        O_EXCL;

#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif

#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif

    const auto descriptor =
        ::openat(
            parent,
            std::string{name}.c_str(),
            flags,
            static_cast<mode_t>(
                0600
            )
        );

    if (descriptor < 0) {
        throw Error{
            "Unable to create temporary storage object: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    return NativeFile{
        descriptor
    };
}

void write_all(
    NativeFile& file,
    std::string_view contents,
    const CancellationToken& cancellation
) {
    std::size_t offset = 0;

    while (
        offset <
        contents.size()
    ) {
        cancellation.throw_if_cancelled();

        const auto written =
            ::write(
                file.get(),
                contents.data() +
                    offset,
                contents.size() -
                    offset
            );

        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }

            throw Error{
                "Unable to write storage object: " +
                std::error_code{
                    errno,
                    std::generic_category()
                }.message()
            };
        }

        if (written == 0) {
            throw Error{
                "Unable to write storage object"
            };
        }

        offset +=
            static_cast<std::size_t>(
                written
            );
    }

    cancellation.throw_if_cancelled();

    while (
        ::fsync(
            file.get()
        ) != 0
    ) {
        if (errno == EINTR) {
            continue;
        }

        throw Error{
            "Unable to flush storage object: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }
}

std::string read_all(
    NativeFile& file,
    const CancellationToken& cancellation
) {
    struct stat info{};

    if (
        ::fstat(
            file.get(),
            &info
        ) != 0
    ) {
        throw Error{
            "Unable to inspect storage object: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    std::string result;

    if (info.st_size > 0) {
        result.reserve(
            static_cast<std::size_t>(
                info.st_size
            )
        );
    }

    std::array<char, io_buffer_size>
        buffer{};

    while (true) {
        cancellation.throw_if_cancelled();

        const auto count =
            ::read(
                file.get(),
                buffer.data(),
                buffer.size()
            );

        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }

            throw Error{
                "Unable to read storage object: " +
                std::error_code{
                    errno,
                    std::generic_category()
                }.message()
            };
        }

        if (count == 0) {
            break;
        }

        result.append(
            buffer.data(),
            static_cast<std::size_t>(
                count
            )
        );
    }

    cancellation.throw_if_cancelled();

    return result;
}

#endif

} // namespace local_disk_internal

} // namespace gungnir::storage
