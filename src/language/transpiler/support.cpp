#include "internal.hpp"

namespace gungnir::language {

namespace transpiler_internal {

std::string escape_line_file(std::string value) {
    std::string escaped;
    escaped.reserve(value.size());

    for (const char character : value) {
        if (character == '\\' || character == '"') {
            escaped.push_back('\\');
        }

        escaped.push_back(character);
    }

    return escaped;
}

std::string framework_base(FrameworkBaseKind kind, std::string_view name) {
    switch (kind) {
    case FrameworkBaseKind::model:
        return "public gungnir::Model<" + std::string{name} + ">";
    case FrameworkBaseKind::controller:
        return "public gungnir::Controller";
    case FrameworkBaseKind::migration:
        return "public gungnir::Migration";
    case FrameworkBaseKind::middleware:
        return "public gungnir::Middleware";
    case FrameworkBaseKind::policy:
        return "public gungnir::Policy";
    case FrameworkBaseKind::event:
        return "public gungnir::Event";
    case FrameworkBaseKind::listener:
        return "public gungnir::Listener";
    case FrameworkBaseKind::notification:
        return "public gungnir::Notification";
    case FrameworkBaseKind::mail:
        return "public gungnir::Mail";
    }

    return {};
}


} // namespace transpiler_internal

} // namespace gungnir::language
