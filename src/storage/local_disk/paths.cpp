#include "internal.hpp"

namespace gungnir::storage {

namespace local_disk_internal {

std::atomic<std::uint64_t>
temporary_sequence{0};

bool is_root_path(
    const std::filesystem::path& value
) {
    return
        value.empty() ||
        value == ".";
}

bool is_within(
    const std::filesystem::path& root,
    const std::filesystem::path& candidate
) {
    auto root_part =
        root.begin();

    auto candidate_part =
        candidate.begin();

    while (
        root_part != root.end()
    ) {
        if (
            candidate_part ==
                candidate.end() ||
            *candidate_part !=
                *root_part
        ) {
            return false;
        }

        ++root_part;
        ++candidate_part;
    }

    return true;
}

std::string filesystem_error(
    std::string_view operation,
    const std::error_code& error
) {
    return
        std::string{operation} +
        ": " +
        error.message();
}

std::uint64_t process_id() noexcept {
#ifdef _WIN32
    return static_cast<std::uint64_t>(
        GetCurrentProcessId()
    );
#else
    return static_cast<std::uint64_t>(
        ::getpid()
    );
#endif
}

std::string temporary_name(
    std::string_view filename
) {
    const auto sequence =
        temporary_sequence.fetch_add(
            1,
            std::memory_order_relaxed
        );

    return
        "." +
        std::string{filename} +
        ".gungnir-" +
        std::to_string(
            process_id()
        ) +
        "-" +
        std::to_string(sequence) +
        ".tmp";
}

bool is_temporary_artifact(
    std::string_view name
) noexcept {
    constexpr std::string_view
        marker{".gungnir-"};

    constexpr std::string_view
        suffix{".tmp"};

    return
        !name.empty() &&
        name.front() == '.' &&
        name.find(marker) !=
            std::string_view::npos &&
        name.size() >
            suffix.size() &&
        name.ends_with(suffix);
}


} // namespace local_disk_internal

} // namespace gungnir::storage
