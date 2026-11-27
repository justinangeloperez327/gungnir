#include "internal.hpp"

namespace gungnir::storage {

std::vector<std::string>
LocalDisk::files(
    std::string_view directory
) const {
    return files(
        directory,
        CancellationToken{}
    );
}

std::vector<std::string>
LocalDisk::files(
    std::string_view directory,
    const CancellationToken& cancellation
) const {
    cancellation.throw_if_cancelled();

    const auto relative =
        validate_relative(
            directory
        );

    std::vector<std::string>
        result;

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
        resolve(directory);

    NativeFile folder;

    try {
        folder =
            open_directory_checked(
                target,
                root_final
            );
    } catch (const Error&) {
        std::error_code error;

        if (
            !std::filesystem::exists(
                target,
                error
            )
        ) {
            return {};
        }

        throw;
    }

    const auto pattern =
        target /
        std::filesystem::path{L"*"};

    WIN32_FIND_DATAW data{};

    const auto search =
        FindFirstFileW(
            pattern.c_str(),
            &data
        );

    if (
        search ==
        INVALID_HANDLE_VALUE
    ) {
        const auto error =
            GetLastError();

        if (
            error ==
                ERROR_FILE_NOT_FOUND
        ) {
            return {};
        }

        throw Error{
            windows_error(
                "Unable to enumerate storage directory",
                error
            )
        };
    }

    struct FindHandle {
        HANDLE value{
            INVALID_HANDLE_VALUE
        };

        ~FindHandle() {
            if (
                value !=
                INVALID_HANDLE_VALUE
            ) {
                FindClose(value);
            }
        }
    } guard{search};

    while (true) {
        cancellation.throw_if_cancelled();

        const std::wstring name{
            data.cFileName
        };

        if (
            name != L"." &&
            name != L".." &&
            (
                data.dwFileAttributes &
                (
                    FILE_ATTRIBUTE_DIRECTORY |
                    FILE_ATTRIBUTE_REPARSE_POINT
                )
            ) == 0
        ) {
            const auto candidate =
                target /
                std::filesystem::path{
                    name
                };

            try {
                const auto verified =
                    open_regular_checked(
                        candidate,
                        root_final,
                        GENERIC_READ
                    );

                if (verified) {
                    auto output =
                        is_root_path(relative)
                            ? std::filesystem::path{
                                name
                              }
                            : relative /
                                std::filesystem::path{
                                    name
                                };

                    result.push_back(
                        output.generic_string()
                    );
                }
            } catch (
                const InvalidPath&
            ) {
                // The entry or a parent changed after enumeration.
                // Never expose a name that no longer resolves inside
                // the pinned storage root.
            }
        }

        if (
            !FindNextFileW(
                guard.value,
                &data
            )
        ) {
            const auto error =
                GetLastError();

            if (
                error ==
                ERROR_NO_MORE_FILES
            ) {
                break;
            }

            throw Error{
                windows_error(
                    "Unable to enumerate storage directory",
                    error
                )
            };
        }
    }
#else
    auto folder =
        open_directory(
            open_root(
                root_,
                root_identity_a_,
                root_identity_b_
            ),
            relative,
            false
        );

    if (!folder) {
        return {};
    }

    const auto duplicate =
        ::dup(
            folder->get()
        );

    if (duplicate < 0) {
        throw Error{
            "Unable to enumerate storage directory: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    struct CloseDirectory {
        void operator()(DIR* directory) const noexcept {
            ::closedir(directory);
        }
    };

    std::unique_ptr<
        DIR,
        CloseDirectory
    > stream{
        ::fdopendir(
            duplicate
        )
    };

    if (!stream) {
        static_cast<void>(
            ::close(
                duplicate
            )
        );

        throw Error{
            "Unable to enumerate storage directory: " +
            std::error_code{
                errno,
                std::generic_category()
            }.message()
        };
    }

    while (true) {
        cancellation.throw_if_cancelled();

        errno = 0;

        auto* entry =
            ::readdir(
                stream.get()
            );

        if (entry == nullptr) {
            if (errno != 0) {
                throw Error{
                    "Unable to enumerate storage directory: " +
                    std::error_code{
                        errno,
                        std::generic_category()
                    }.message()
                };
            }

            break;
        }

        const std::string_view name{
            entry->d_name
        };

        if (
            name == "." ||
            name == ".."
        ) {
            continue;
        }

        struct stat info{};

        if (
            ::fstatat(
                folder->get(),
                entry->d_name,
                &info,
                AT_SYMLINK_NOFOLLOW
            ) != 0
        ) {
            if (errno == ENOENT) {
                continue;
            }

            throw Error{
                "Unable to inspect storage directory entry: " +
                std::error_code{
                    errno,
                    std::generic_category()
                }.message()
            };
        }

        if (!S_ISREG(info.st_mode)) {
            continue;
        }

        auto output =
            is_root_path(relative)
                ? std::filesystem::path{
                    name
                  }
                : relative /
                    std::filesystem::path{
                        name
                    };

        result.push_back(
            output.generic_string()
        );
    }
#endif

    std::sort(
        result.begin(),
        result.end()
    );

    cancellation.throw_if_cancelled();

    return result;
}


} // namespace gungnir::storage
