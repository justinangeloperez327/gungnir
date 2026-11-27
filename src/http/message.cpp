#include <gungnir/http/message.hpp>
#include <gungnir/security/security.hpp>

#include "header_fields.hpp"

#include <charconv>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gungnir::http::wire {

namespace {

std::string_view trim(std::string_view value) {
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
        value.remove_prefix(1);
    }

    while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) {
        value.remove_suffix(1);
    }

    return value;
}

std::optional<Method> parse_method(std::string_view value) {
    if (value == "GET") {
        return Method::get;
    }
    if (value == "POST") {
        return Method::post;
    }
    if (value == "PUT") {
        return Method::put;
    }
    if (value == "PATCH") {
        return Method::patch;
    }
    if (value == "DELETE") {
        return Method::delete_;
    }
    if (value == "OPTIONS") {
        return Method::options;
    }
    if (value == "HEAD") {
        return Method::head;
    }
    return std::nullopt;
}

std::string_view reason_phrase(int status) noexcept {
    switch (status) {
        case 200: return "OK";
        case 201: return "Created";
        case 202: return "Accepted";
        case 204: return "No Content";
        case 301: return "Moved Permanently";
        case 302: return "Found";
        case 303: return "See Other";
        case 307: return "Temporary Redirect";
        case 308: return "Permanent Redirect";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 409: return "Conflict";
        case 413: return "Payload Too Large";
        case 415: return "Unsupported Media Type";
        case 422: return "Unprocessable Content";
        case 429: return "Too Many Requests";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        case 501: return "Not Implemented";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        default: return "Unknown";
    }
}

void validate_header(std::string_view name, std::string_view value) {
    if (
        !security::valid_header_name(name) ||
        !security::valid_header_value(value)
    ) {
        throw std::invalid_argument("Invalid HTTP header");
    }
}

} // namespace

namespace detail {

HeaderFields parse_header_fields(std::string_view block) {
    HeaderFields result;

    std::size_t cursor = 0;
    while (cursor < block.size()) {
        const auto line_end = block.find("\r\n", cursor);
        const auto end = line_end == std::string_view::npos
            ? block.size()
            : line_end;

        const auto line = block.substr(cursor, end - cursor);
        const auto colon = line.find(':');
        if (colon == std::string_view::npos) {
            throw std::invalid_argument("Invalid HTTP header");
        }

        const auto raw_name = line.substr(0, colon);
        const auto name = trim(raw_name);
        const auto value = trim(line.substr(colon + 1));

        if (
            raw_name != name ||
            !security::valid_header_name(name) ||
            !security::valid_header_value(value)
        ) {
            throw std::invalid_argument("Invalid HTTP header");
        }

        std::string lower_name{name};
        for (auto& character : lower_name) {
            if (character >= 'A' && character <= 'Z') {
                character = static_cast<char>(character - 'A' + 'a');
            }
        }

        if (lower_name == "traceparent") ++result.traceparent_count;
        if (lower_name == "host") {
            if (result.host_seen || value.empty()) {
                throw std::invalid_argument("Invalid Host header");
            }

            result.host_seen = true;
        }

        if (lower_name == "content-length") {
            if (result.content_length) {
                throw std::invalid_argument(
                    "Duplicate Content-Length is not allowed"
                );
            }

            std::size_t parsed = 0;
            const auto* begin = value.data();
            const auto* value_end = value.data() + value.size();
            const auto parse = std::from_chars(begin, value_end, parsed);
            if (parse.ec != std::errc{} || parse.ptr != value_end) {
                throw std::invalid_argument("Invalid Content-Length");
            }
            result.content_length = parsed;
        }

        if (lower_name == "transfer-encoding") {
            throw std::invalid_argument(
                "Transfer-Encoding is not supported by this HTTP backend"
            );
        }

        result.fields.emplace_back(std::move(lower_name), std::string{value});

        if (line_end == std::string_view::npos) {
            break;
        }
        cursor = line_end + 2;
    }

    return result;
}

} // namespace detail

Request parse_request(
    std::string_view message,
    CancellationToken cancellation,
    bool secure
) {
    const auto header_end = message.find("\r\n\r\n");
    if (header_end == std::string_view::npos) {
        throw std::invalid_argument("Incomplete HTTP request headers");
    }

    const auto request_line_end = message.find("\r\n");
    if (
        request_line_end == std::string_view::npos ||
        request_line_end > header_end
    ) {
        throw std::invalid_argument("Invalid HTTP request line");
    }

    const auto request_line = message.substr(0, request_line_end);
    const auto first_space = request_line.find(' ');
    const auto second_space = first_space == std::string_view::npos
        ? std::string_view::npos
        : request_line.find(' ', first_space + 1);

    if (
        first_space == std::string_view::npos ||
        second_space == std::string_view::npos
    ) {
        throw std::invalid_argument("Invalid HTTP request line");
    }

    const auto method_value = request_line.substr(0, first_space);
    const auto method = parse_method(method_value);
    if (!method) {
        throw std::invalid_argument("Unsupported HTTP method");
    }

    auto target = request_line.substr(
        first_space + 1,
        second_space - first_space - 1
    );
    const auto version = request_line.substr(second_space + 1);

    if (version != "HTTP/1.1" && version != "HTTP/1.0") {
        throw std::invalid_argument("Unsupported HTTP version");
    }

    if (target.empty() || target.front() != '/') {
        throw std::invalid_argument("Unsupported HTTP request target");
    }

    const auto block_start = request_line_end + 2;
    auto parsed = detail::parse_header_fields(
        block_start >= header_end
            ? std::string_view{}
            : message.substr(block_start, header_end - block_start)
    );
    auto& headers = parsed.fields;
    const auto content_length = parsed.content_length;
    const auto host_seen = parsed.host_seen;
    const auto traceparent_count = parsed.traceparent_count;

    if (version == "HTTP/1.1" && !host_seen) {
        throw std::invalid_argument(
            "HTTP/1.1 requires exactly one Host header"
        );
    }

    const auto body_offset = header_end + 4;
    auto body = message.substr(body_offset);

    if (content_length) {
        if (body.size() < *content_length) {
            throw std::invalid_argument("Incomplete HTTP request body");
        }
        body = body.substr(0, *content_length);
    } else {
        body = {};
    }

    Request request{
        *method,
        std::string{target.empty() ? std::string_view{"/"} : target},
        std::string{body},
        std::move(cancellation),
        secure
    };

    for (auto& [name, value] : headers) {
        request.set_header(std::move(name), std::move(value));
    }
    // traceparent is a single-valued identity header. Ignore ambiguous duplicate
    // identities while preserving normal request handling and other headers.
    if (traceparent_count > 1) request.set_header("traceparent", "");

    return request;
}

std::string serialize_response(
    const Response& response,
    bool omit_body,
    ConnectionDirective connection
) {
    std::string output;
    output.reserve(response.body().size() + 256);

    output += "HTTP/1.1 ";
    output += std::to_string(response.status());
    output += ' ';
    output += reason_phrase(response.status());
    output += "\r\n";

    for (const auto& [name, value] : response.headers()) {
        if (
            name == "content-length" ||
            name == "connection" ||
            name == "transfer-encoding"
        ) {
            continue;
        }

        validate_header(name, value);
        output += name;
        output += ": ";
        output += value;
        output += "\r\n";
    }

    for (const auto& cookie : response.cookies()) {
        output += "set-cookie: ";
        output += serialize_cookie(cookie);
        output += "\r\n";
    }

    output += "content-length: ";
    output += std::to_string(response.body().size());
    output += "\r\n";
    output += "connection: ";
    output += connection == ConnectionDirective::keep_alive
        ? "keep-alive"
        : "close";
    output += "\r\n";
    output += "\r\n";

    if (!omit_body) {
        output.append(response.body());
    }

    return output;
}

std::string serialize_stream_headers(
    const Response& response,
    bool omit_body,
    ConnectionDirective connection
) {
    std::string output;
    output.reserve(256);

    output += "HTTP/1.1 ";
    output +=
        std::to_string(
            response.status()
        );
    output += ' ';
    output +=
        reason_phrase(
            response.status()
        );
    output += "\r\n";

    for (
        const auto& [name, value] :
        response.headers()
    ) {
        if (
            name == "content-length" ||
            name == "connection" ||
            name == "transfer-encoding"
        ) {
            continue;
        }

        validate_header(
            name,
            value
        );

        output += name;
        output += ": ";
        output += value;
        output += "\r\n";
    }

    for (
        const auto& cookie :
        response.cookies()
    ) {
        output += "set-cookie: ";
        output +=
            serialize_cookie(cookie);
        output += "\r\n";
    }

    if (!omit_body) {
        output +=
            "transfer-encoding: chunked\r\n";
    }

    output += "connection: ";

    output +=
        connection ==
            ConnectionDirective::
                keep_alive
        ? "keep-alive"
        : "close";

    output += "\r\n\r\n";

    return output;
}

std::string serialize_chunk(
    std::string_view chunk
) {
    if (chunk.empty()) {
        return {};
    }

    std::ostringstream output;
    output << std::hex <<
        chunk.size() <<
        "\r\n";

    auto result =
        output.str();

    result.append(
        chunk.data(),
        chunk.size()
    );

    result += "\r\n";

    return result;
}

std::string serialize_chunk_end() {
    return "0\r\n\r\n";
}

bool request_keep_alive(const Request& request) noexcept {
    const auto connection = request.header("connection");
    if (connection == "close" || connection == "Close") {
        return false;
    }

    return true;
}

} // namespace gungnir::http::wire
