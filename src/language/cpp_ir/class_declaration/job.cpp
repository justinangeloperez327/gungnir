#include "../internal.hpp"

namespace gungnir::language {

// Job payload serialization and handle() adapter.
auto CppIrLoweringRenderer::emit_job_members(std::ostringstream& block, std::size_t id) -> void {
    const auto& declaration = s.declarations[id];
    const auto& resolution = p.declarations()[id];
    if (
        declaration.kind ==
        DeclarationKind::job
    ) {
        block
            << "std::string payload() const override "
               "{ return gungnir::Json::object({";

        for (auto field_id : resolution.fields) {
            const auto& field = symbol(field_id);
            if (
                field.kind !=
                ResolvedSymbolKind::injection
            ) {
                block
                    << '{'
                    << quote(field.name)
                    << ",gungnir::http::make_json("
                    << field.name
                    << ")},";
            }
        }

        block << "}).dump(); }\n";

        const bool injectable = std::any_of(
            resolution.fields.begin(),
            resolution.fields.end(),
            [&](auto field_id) {
                return symbol(field_id).kind ==
                    ResolvedSymbolKind::injection;
            }
        );

        if (injectable) block << "template<class Resolver> requires (std::same_as<Resolver,gungnir::Container> || std::same_as<Resolver,gungnir::ServiceScope>) ";
        block
            << "static "
            << declaration.name
            << " from_payload(std::string_view text"
            << (
                injectable
                    ? ", Resolver& container"
                    : ""
            )
            << ") { auto value = "
               "gungnir::Json::parse(text); return "
            << declaration.name
            << '(';

        bool comma = false;
        for (auto field_id : resolution.fields) {
            const auto& field = symbol(field_id);

            if (comma) {
                block << ',';
            }
            comma = true;

            if (
                field.kind ==
                ResolvedSymbolKind::injection
            ) {
                block
                    << "container.template resolve<"
                    << type(field.type)
                    << ">()";
            } else {
                block
                    << "gungnir::language::runtime::"
                       "required<"
                    << type(field.type)
                    << ">(value,"
                    << quote(field.name)
                    << ')';
            }
        }

        block << "); }\n";

        const auto it = std::find_if(
            declaration.methods.begin(),
            declaration.methods.end(),
            [](const auto& method) {
                return method.name == "handle";
            }
        );

        block
            << "static void register_job("
               "gungnir::queue::Worker& worker"
            << (
                injectable
                    ? ", gungnir::Container& container"
                    : ""
            )
            << ") { worker.handle(std::string{"
               "event_name},["
            << (injectable ? "&container" : "")
            << "](std::string_view payload) { "
            << (injectable ? "auto scope = container.scope(); " : "")
            << "auto job = from_payload(payload"
            << (injectable ? ",scope" : "")
            << "); "
            << (
                it->asynchronous
                    ? "gungnir::language::runtime::"
                      "wait(job.handle());"
                    : "job.handle();"
            )
            << " }); }\n";

        if (injectable) {
            block
                << "static void register_job("
                   "gungnir::queue::Worker& worker, "
                   "std::weak_ptr<gungnir::Container> "
                   "owner) { worker.handle(std::string{"
                   "event_name},[owner](std::string_view "
                   "payload) { auto container = "
                   "owner.lock(); if (!container) throw "
                   "std::logic_error(\"Job application "
                   "is no longer available\"); auto scope = container->scope(); auto job "
                   "= from_payload(payload,scope); "
                << (
                    it->asynchronous
                        ? "gungnir::language::runtime::"
                          "wait(job.handle());"
                        : "job.handle();"
                )
                << " }); }\n";
        }
    }
}

} // namespace gungnir::language
