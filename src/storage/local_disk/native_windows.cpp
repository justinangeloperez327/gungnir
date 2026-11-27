#include "internal.hpp"

namespace gungnir::storage {

namespace local_disk_internal {

#if defined(_WIN32)

std::string windows_error(
    std::string_view operation,
    DWORD code
) {
    return
        std::string{operation} +
        " (Windows error " +
        std::to_string(code) +
        ")";
}

void flush_directory_best_effort(
    HANDLE handle
) {
    if (
        FlushFileBuffers(handle)
    ) {
        return;
    }

    const auto error =
        GetLastError();

    if (
        error ==
            ERROR_INVALID_HANDLE ||
        error ==
            ERROR_ACCESS_DENIED
    ) {
        return;
    }

    throw Error{
        windows_error(
            "Unable to flush storage directory metadata",
            error
        )
    };
}

std::uint64_t file_index(
    const BY_HANDLE_FILE_INFORMATION& info
) noexcept {
    return
        (
            static_cast<std::uint64_t>(
                info.nFileIndexHigh
            ) <<
            32U
        ) |
        static_cast<std::uint64_t>(
            info.nFileIndexLow
        );
}

BY_HANDLE_FILE_INFORMATION file_information(
    HANDLE handle,
    std::string_view operation
) {
    BY_HANDLE_FILE_INFORMATION info{};

    if (
        !GetFileInformationByHandle(
            handle,
            &info
        )
    ) {
        throw Error{
            windows_error(
                operation,
                GetLastError()
            )
        };
    }

    return info;
}

std::wstring final_path(
    HANDLE handle
) {
    std::vector<wchar_t>
        buffer(1024);

    while (true) {
        const auto length =
            GetFinalPathNameByHandleW(
                handle,
                buffer.data(),
                static_cast<DWORD>(
                    buffer.size()
                ),
                FILE_NAME_NORMALIZED |
                    VOLUME_NAME_DOS
            );

        if (length == 0) {
            throw Error{
                windows_error(
                    "Unable to resolve storage handle path",
                    GetLastError()
                )
            };
        }

        if (
            length <
            buffer.size()
        ) {
            return std::wstring{
                buffer.data(),
                length
            };
        }

        buffer.resize(
            static_cast<std::size_t>(
                length
            ) +
            1
        );
    }
}

std::wstring normalized_native_path(
    std::wstring value
) {
    constexpr std::wstring_view
        unc_prefix{
            L"\\\\?\\UNC\\"
        };

    constexpr std::wstring_view
        device_prefix{
            L"\\\\?\\"
        };

    if (
        value.starts_with(
            unc_prefix
        )
    ) {
        value =
            L"\\" +
            value.substr(
                unc_prefix.size()
            );
    } else if (
        value.starts_with(
            device_prefix
        )
    ) {
        value.erase(
            0,
            device_prefix.size()
        );
    }

    std::replace(
        value.begin(),
        value.end(),
        L'/',
        L'\\'
    );

    while (
        value.size() > 3 &&
        value.back() == L'\\'
    ) {
        value.pop_back();
    }

    for (auto& character : value) {
        character =
            static_cast<wchar_t>(
                std::towlower(
                    character
                )
            );
    }

    return value;
}

bool native_path_within(
    const std::wstring& root,
    const std::wstring& candidate
) {
    if (
        candidate.size() <
        root.size() ||
        candidate.compare(
            0,
            root.size(),
            root
        ) != 0
    ) {
        return false;
    }

    return
        candidate.size() ==
            root.size() ||
        candidate[root.size()] ==
            L'\\';
}

void reject_reparse(
    HANDLE handle,
    std::string_view path
) {
    const auto info =
        file_information(
            handle,
            "Unable to inspect storage handle"
        );

    if (
        (
            info.dwFileAttributes &
            FILE_ATTRIBUTE_REPARSE_POINT
        ) != 0
    ) {
        throw InvalidPath{
            std::string{path}
        };
    }
}

NativeFile open_root(
    const std::filesystem::path& root,
    std::uint64_t identity_a,
    std::uint64_t identity_b
) {
    const auto handle =
        CreateFileW(
            root.c_str(),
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
                "Unable to open storage root",
                GetLastError()
            )
        };
    }

    NativeFile result{handle};

    reject_reparse(
        result.get(),
        root.generic_string()
    );

    const auto info =
        file_information(
            result.get(),
            "Unable to inspect storage root"
        );

    if (
        static_cast<std::uint64_t>(
            info.dwVolumeSerialNumber
        ) != identity_a ||
        file_index(info) !=
            identity_b
    ) {
        throw InvalidPath{
            root.generic_string()
        };
    }

    return result;
}

NativeFile open_directory_checked(
    const std::filesystem::path& path,
    const std::wstring& root_final,
    DWORD access) {
    const auto handle =
        CreateFileW(
            path.c_str(),
            access,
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
                "Unable to open storage directory",
                GetLastError()
            )
        };
    }

    NativeFile result{handle};

    reject_reparse(
        result.get(),
        path.generic_string()
    );

    const auto actual =
        normalized_native_path(
            final_path(
                result.get()
            )
        );

    if (
        !native_path_within(
            root_final,
            actual
        )
    ) {
        throw InvalidPath{
            path.generic_string()
        };
    }

    return result;
}

std::optional<NativeFile> open_regular_checked(
    const std::filesystem::path& path,
    const std::wstring& root_final,
    DWORD access
) {
    const auto handle =
        CreateFileW(
            path.c_str(),
            access |
                FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ |
                FILE_SHARE_WRITE |
                FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL |
                FILE_FLAG_OPEN_REPARSE_POINT,
            nullptr
        );

    if (
        handle ==
        INVALID_HANDLE_VALUE
    ) {
        const auto error =
            GetLastError();

        if (
            error ==
                ERROR_FILE_NOT_FOUND ||
            error ==
                ERROR_PATH_NOT_FOUND
        ) {
            return std::nullopt;
        }

        throw Error{
            windows_error(
                "Unable to open storage object",
                error
            )
        };
    }

    NativeFile result{handle};

    reject_reparse(
        result.get(),
        path.generic_string()
    );

    const auto actual =
        normalized_native_path(
            final_path(
                result.get()
            )
        );

    if (
        !native_path_within(
            root_final,
            actual
        )
    ) {
        throw InvalidPath{
            path.generic_string()
        };
    }

    const auto info =
        file_information(
            result.get(),
            "Unable to inspect storage object"
        );

    if (
        (
            info.dwFileAttributes &
            FILE_ATTRIBUTE_DIRECTORY
        ) != 0
    ) {
        return std::nullopt;
    }

    return result;
}

void mark_delete(
    HANDLE handle
) {
    FILE_DISPOSITION_INFO info{};
    info.DeleteFile = TRUE;

    if (
        !SetFileInformationByHandle(
            handle,
            FileDispositionInfo,
            &info,
            sizeof(info)
        )
    ) {
        throw Error{
            windows_error(
                "Unable to remove storage object",
                GetLastError()
            )
        };
    }
}

void rename_handle(
    HANDLE source,
    HANDLE destination_directory,
    std::wstring_view destination_name,
    bool replace
) {
    // Use the native rename service to preserve the checked destination
    // directory handle without resolving a destination pathname again.
    using SetInformation = NTSTATUS (NTAPI*)(
        HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS
    );
    using StatusError = ULONG (NTAPI*)(NTSTATUS);
    static const auto module = GetModuleHandleW(L"ntdll.dll");
    static const auto set_information = module ? reinterpret_cast<SetInformation>(
        GetProcAddress(module, "NtSetInformationFile")
    ) : nullptr;
    static const auto status_error = module ? reinterpret_cast<StatusError>(
        GetProcAddress(module, "RtlNtStatusToDosError")
    ) : nullptr;
    if (!set_information || !status_error) {
        throw Error{"Windows handle-based storage renames are unavailable"};
    }
    if (destination_name.size() >
        (std::numeric_limits<ULONG>::max() - sizeof(FILE_RENAME_INFO)) / sizeof(wchar_t)) {
        throw Error{"Storage destination filename is too long"};
    }
    const auto bytes =
        destination_name.size() *
        sizeof(wchar_t);

    std::vector<std::byte> buffer(
        sizeof(FILE_RENAME_INFO) +
        bytes
    );

    auto* info =
        reinterpret_cast<
            FILE_RENAME_INFO*
        >(buffer.data());

    info->ReplaceIfExists =
        replace
            ? TRUE
            : FALSE;

    info->RootDirectory =
        destination_directory;

    info->FileNameLength =
        static_cast<DWORD>(
            bytes
        );

    std::memcpy(
        info->FileName,
        destination_name.data(),
        bytes
    );

    IO_STATUS_BLOCK completion{};
    // FileRenameInformation is class 10. winternl.h exposes only a subset
    // of FILE_INFORMATION_CLASS; its documented native layout matches
    // FILE_RENAME_INFO for this operation.
    const auto status = set_information(
        source, &completion, info, static_cast<ULONG>(buffer.size()),
        static_cast<FILE_INFORMATION_CLASS>(10)
    );
    if (status < 0) {
        throw Error{
            windows_error(
                "Unable to move storage object",
                status_error(status)
            )
        };
    }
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

        const auto remaining =
            contents.size() -
            offset;

        const auto chunk =
            static_cast<DWORD>(
                std::min<std::size_t>(
                    remaining,
                    static_cast<std::size_t>(
                        std::numeric_limits<
                            DWORD
                        >::max()
                    )
                )
            );

        DWORD written = 0;

        if (
            !WriteFile(
                file.get(),
                contents.data() +
                    offset,
                chunk,
                &written,
                nullptr
            ) ||
            written == 0
        ) {
            throw Error{
                windows_error(
                    "Unable to write storage object",
                    GetLastError()
                )
            };
        }

        offset +=
            static_cast<std::size_t>(
                written
            );
    }

    cancellation.throw_if_cancelled();

    if (
        !FlushFileBuffers(
            file.get()
        )
    ) {
        throw Error{
            windows_error(
                "Unable to flush storage object",
                GetLastError()
            )
        };
    }
}

std::string read_all(
    NativeFile& file,
    const CancellationToken& cancellation
) {
    std::string result;

    std::array<char, io_buffer_size>
        buffer{};

    while (true) {
        cancellation.throw_if_cancelled();

        DWORD read = 0;

        if (
            !ReadFile(
                file.get(),
                buffer.data(),
                static_cast<DWORD>(
                    buffer.size()
                ),
                &read,
                nullptr
            )
        ) {
            throw Error{
                windows_error(
                    "Unable to read storage object",
                    GetLastError()
                )
            };
        }

        if (read == 0) {
            break;
        }

        result.append(
            buffer.data(),
            static_cast<std::size_t>(
                read
            )
        );
    }

    cancellation.throw_if_cancelled();

    return result;
}

#endif

} // namespace local_disk_internal

} // namespace gungnir::storage
