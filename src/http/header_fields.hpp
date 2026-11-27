#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gungnir::http::wire::detail {

// Header fields of an HTTP/1.x request, validated with the rules the server
// applies before buffering a body and again before dispatch. Keeping a single
// parser means framing (Content-Length / Transfer-Encoding) can never be
// interpreted differently by the two stages.
struct HeaderFields {
    std::vector<std::pair<std::string, std::string>> fields;
    std::optional<std::size_t> content_length;
    bool host_seen = false;
    unsigned traceparent_count = 0;
};

// `block` is the header section between the request line's CRLF and the
// blank line: field lines separated by CRLF, without a trailing CRLF. An
// empty block means the request has no header fields.
//
// Throws std::invalid_argument for malformed or forbidden fields.
[[nodiscard]] HeaderFields parse_header_fields(std::string_view block);

} // namespace gungnir::http::wire::detail
