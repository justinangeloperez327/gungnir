#include "internal.hpp"

namespace gungnir::language {

namespace cpp_ir_internal {

std::string quote(std::string_view value) { std::ostringstream out; out << '"'; for (const char raw : value) { const auto c = static_cast<unsigned char>(raw); if (c == '\\' || c == '"') out << '\\' << c; else if (c == '\n') out << "\\n"; else if (c == '\r') out << "\\r"; else if (c == '\t') out << "\\t"; else if (c < 32) out << '\\' << std::oct << std::setw(3) << std::setfill('0') << unsigned(c) << std::dec; else out << c; } out << '"'; return out.str(); }


} // namespace cpp_ir_internal

} // namespace gungnir::language
