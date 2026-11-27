#pragma once

// Internal to LocalDisk; split across the translation units in this
// directory. Not installed.

#include <gungnir/storage/local_disk.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <limits>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <winternl.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include <gungnir/storage/error.hpp>

namespace gungnir::storage {

namespace local_disk_internal {

constexpr std::size_t io_buffer_size =
    64 * 1024;

// Defined in paths.cpp; shared by every translation unit.
extern std::atomic<std::uint64_t>
temporary_sequence;

[[nodiscard]]
bool is_root_path(
    const std::filesystem::path& value
);

[[nodiscard]]
bool is_within(
    const std::filesystem::path& root,
    const std::filesystem::path& candidate
);

[[nodiscard]]
std::string filesystem_error(
    std::string_view operation,
    const std::error_code& error
);

[[nodiscard]]
std::uint64_t process_id()
    noexcept;

[[nodiscard]]
std::string temporary_name(
    std::string_view filename
);

[[nodiscard]]
bool is_temporary_artifact(
    std::string_view name
) noexcept;

#ifdef _WIN32

class NativeFile {
public:
    explicit NativeFile(
        HANDLE handle =
            INVALID_HANDLE_VALUE
    ) noexcept
        : handle_(handle) {}

    ~NativeFile() {
        close();
    }

    NativeFile(
        const NativeFile&
    ) = delete;

    NativeFile& operator=(
        const NativeFile&
    ) = delete;

    NativeFile(
        NativeFile&& other
    ) noexcept
        : handle_(
            std::exchange(
                other.handle_,
                INVALID_HANDLE_VALUE
            )
          ) {}

    NativeFile& operator=(
        NativeFile&& other
    ) noexcept {
        if (this == &other) {
            return *this;
        }

        close();

        handle_ =
            std::exchange(
                other.handle_,
                INVALID_HANDLE_VALUE
            );

        return *this;
    }

    [[nodiscard]]
    HANDLE get() const noexcept {
        return handle_;
    }

    [[nodiscard]]
    explicit operator bool()
        const noexcept {
        return
            handle_ !=
            INVALID_HANDLE_VALUE;
    }

    void close() noexcept {
        if (*this) {
            CloseHandle(handle_);
            handle_ =
                INVALID_HANDLE_VALUE;
        }
    }

private:
    HANDLE handle_;
};

[[nodiscard]]
std::string windows_error(
    std::string_view operation,
    DWORD code
);

void flush_directory_best_effort(
    HANDLE handle
);

[[nodiscard]]
std::uint64_t file_index(
    const BY_HANDLE_FILE_INFORMATION& info
) noexcept;

[[nodiscard]]
BY_HANDLE_FILE_INFORMATION
file_information(
    HANDLE handle,
    std::string_view operation
);

[[nodiscard]]
std::wstring final_path(
    HANDLE handle
);

[[nodiscard]]
std::wstring normalized_native_path(
    std::wstring value
);

[[nodiscard]]
bool native_path_within(
    const std::wstring& root,
    const std::wstring& candidate
);

void reject_reparse(
    HANDLE handle,
    std::string_view path
);

[[nodiscard]]
NativeFile open_root(
    const std::filesystem::path& root,
    std::uint64_t identity_a,
    std::uint64_t identity_b
);

[[nodiscard]]
NativeFile open_directory_checked(
    const std::filesystem::path& path,
    const std::wstring& root_final,
    DWORD access =
        FILE_LIST_DIRECTORY |
        FILE_READ_ATTRIBUTES |
        FILE_TRAVERSE
);

[[nodiscard]]
std::optional<NativeFile>
open_regular_checked(
    const std::filesystem::path& path,
    const std::wstring& root_final,
    DWORD access
);

void mark_delete(
    HANDLE handle
);

void rename_handle(
    HANDLE source,
    HANDLE destination_directory,
    std::wstring_view destination_name,
    bool replace
);

void write_all(
    NativeFile& file,
    std::string_view contents,
    const CancellationToken& cancellation
);

[[nodiscard]]
std::string read_all(
    NativeFile& file,
    const CancellationToken& cancellation
);

#else

class NativeFile {
public:
    explicit NativeFile(
        int descriptor = -1
    ) noexcept
        : descriptor_(descriptor) {}

    ~NativeFile() {
        close();
    }

    NativeFile(
        const NativeFile&
    ) = delete;

    NativeFile& operator=(
        const NativeFile&
    ) = delete;

    NativeFile(
        NativeFile&& other
    ) noexcept
        : descriptor_(
            std::exchange(
                other.descriptor_,
                -1
            )
          ) {}

    NativeFile& operator=(
        NativeFile&& other
    ) noexcept {
        if (this == &other) {
            return *this;
        }

        close();

        descriptor_ =
            std::exchange(
                other.descriptor_,
                -1
            );

        return *this;
    }

    [[nodiscard]]
    int get() const noexcept {
        return descriptor_;
    }

    [[nodiscard]]
    explicit operator bool()
        const noexcept {
        return descriptor_ >= 0;
    }

    void close() noexcept {
        if (*this) {
            static_cast<void>(
                ::close(
                    descriptor_
                )
            );

            descriptor_ = -1;
        }
    }

private:
    int descriptor_;
};

void sync_directory(
    int descriptor
);

[[nodiscard]]
int directory_flags() noexcept;

[[nodiscard]]
int file_read_flags() noexcept;

[[nodiscard]]
NativeFile open_root(
    const std::filesystem::path& root,
    std::uint64_t identity_a,
    std::uint64_t identity_b
);

[[nodiscard]]
std::vector<std::string>
components(
    const std::filesystem::path& relative
);

[[nodiscard]]
std::optional<NativeFile>
open_child_directory(
    int parent,
    std::string_view name,
    bool create
);

struct ParentHandle {
    NativeFile directory;
    std::string name;
};

[[nodiscard]]
std::optional<ParentHandle>
open_parent(
    NativeFile root,
    const std::filesystem::path& relative,
    bool create
);

[[nodiscard]]
std::optional<NativeFile>
open_directory(
    NativeFile root,
    const std::filesystem::path& relative,
    bool create
);

[[nodiscard]]
std::optional<NativeFile>
open_regular(
    int parent,
    std::string_view name
);

[[nodiscard]]
NativeFile create_exclusive_at(
    int parent,
    std::string_view name
);

void write_all(
    NativeFile& file,
    std::string_view contents,
    const CancellationToken& cancellation
);

[[nodiscard]]
std::string read_all(
    NativeFile& file,
    const CancellationToken& cancellation
);

#endif

} // namespace local_disk_internal

using namespace local_disk_internal;

} // namespace gungnir::storage
