#include "internal.hpp"

namespace gungnir::http::detail {

namespace server_internal {

std::string lowercase(
    std::string_view value
) {
    std::string result{value};

    for (auto& character : result) {
        if (
            character >= 'A' &&
            character <= 'Z'
        ) {
            character =
                static_cast<char>(
                    character - 'A' + 'a'
                );
        }
    }

    return result;
}

std::size_t request_content_length(
    std::string_view headers
) {
    // `headers` is the request line plus header fields, without the blank
    // line. Framing must use the exact parser that dispatch uses.
    const auto request_line_end =
        headers.find("\r\n");

    if (
        request_line_end ==
        std::string_view::npos
    ) {
        return 0;
    }

    return wire::detail::parse_header_fields(
        headers.substr(request_line_end + 2)
    ).content_length.value_or(0);
}

std::optional<std::size_t> request_size(
    const std::string& buffer,
    const RuntimeOptions& options
) {
    const auto header_end =
        buffer.find(
            "\r\n\r\n"
        );

    if (
        header_end ==
        std::string::npos
    ) {
        if (
            buffer.size() >
            options.max_header_bytes
        ) {
            throw HeaderLimitError{};
        }

        if (
            buffer.size() >
            options.max_request_bytes
        ) {
            throw std::length_error(
                "HTTP request is too large"
            );
        }

        return std::nullopt;
    }

    const auto header_size =
        header_end + 4;

    if (
        header_size >
        options.max_header_bytes
    ) {
        throw HeaderLimitError{};
    }

    const auto body_size =
        request_content_length(
            std::string_view{
                buffer
            }.substr(
                0,
                header_end
            )
        );

    if (
        header_size >
            options.max_request_bytes ||
        body_size >
            options.max_request_bytes -
                header_size
    ) {
        throw std::length_error(
            "HTTP request is too large"
        );
    }

    const auto expected =
        header_size + body_size;

    if (
        buffer.size() <
        expected
    ) {
        return std::nullopt;
    }

    return expected;
}

bool raw_http_1_0(
    std::string_view raw
) noexcept {
    const auto line_end =
        raw.find(
            "\r\n"
        );

    if (
        line_end ==
        std::string_view::npos
    ) {
        return false;
    }

    return
        raw.substr(
            0,
            line_end
        ).ends_with(
            " HTTP/1.0"
        );
}

bool keep_alive_for(
    std::string_view raw,
    const Request& request,
    const RuntimeOptions& options,
    std::size_t served
) {
    if (
        !options.keep_alive ||
        served >=
            options.max_requests_per_connection
    ) {
        return false;
    }

    const auto connection =
        lowercase(
            request.header(
                "connection"
            )
        );

    if (
        raw_http_1_0(raw)
    ) {
        return
            connection ==
            "keep-alive";
    }

    return connection != "close";
}

Response error_response(
    int status,
    std::string body
) {
    return Response::text(
        std::move(body),
        status
    );
}

Response overload_response() {
    auto response =
        Response::text(
            "Service Unavailable",
            503
        );

    response.header(
        "retry-after",
        "1"
    );

    return response;
}

void record_overload() noexcept {
    try {
        observability::
            global_meter()
            ->counter(
                "http.server.overload.count"
            )
            .add();
    } catch (...) {
    }
}


} // namespace server_internal

} // namespace gungnir::http::detail
