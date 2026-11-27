#include "internal.hpp"

namespace gungnir::language {

auto ValidationEngine::statements(const std::vector<SyntaxId>& body) -> void {
    for (auto id : body) {
        const auto s = v.syntax_.statements[id];
        if (s.kind == SyntaxStatementKind::throw_) {
            if (s.expression == invalid_id) {
                if (catch_scopes.empty()) report(s.origin,"Rethrow requires an enclosing catch in this callable", "GNR2380");
                else v.syntax_.statements[id].name = "gnr_exception_" + std::to_string(catch_scopes.back());
            } else {
                const auto thrown = expression(s.expression);
                if (thrown != type_id("string") && !error_type(thrown)) report(s.origin,"throw requires an Error or a string message", "GNR2380");
            }
        } else if (s.kind == SyntaxStatementKind::try_) {
            const auto previous = narrowed;
            NullFacts writes; statement_writes(s.body, writes);
            scopes.emplace_back(); statements(s.body); scopes.pop_back();
            auto merged = narrowed;
            bool continues = block_flow(s.body).falls_through;
            std::unordered_set<TypeId> caught;
            bool catches_all = false, catches_http = false;
            for (const auto handler_id : s.alternative) {
                const auto& handler = v.syntax_.statements[handler_id];
                if (handler.kind != SyntaxStatementKind::catch_) { report(handler.origin,"try requires catch handlers", "GNR2380"); continue; }
                const auto caught_type = handler.declared_type ? resolve(*handler.declared_type) : type_id("Value");
                if (!error_type(caught_type)) report(handler.origin,"catch requires a non-optional built-in error type", "GNR2380");
                if (catches_all || !caught.insert(caught_type).second || (catches_http && (type(caught_type).name == "AuthenticationError" || type(caught_type).name == "AuthorizationError")))
                    report(handler.origin,"Unreachable catch clause; put specific error types before Error", "GNR2380");
                catches_all |= type(caught_type).name == "Error";
                catches_http |= type(caught_type).name == "HttpError";
                narrowed = previous; invalidate_facts(writes);
                scopes.emplace_back();
                const auto binding = symbol({ResolvedSymbolKind::local,handler.name,handler.name,caught_type,invalid_id,true});
                v.bindings_[handler_id] = binding; bind(handler.name,binding,handler.origin);
                catch_scopes.push_back(id); statements(handler.body); catch_scopes.pop_back(); scopes.pop_back();
                if (block_flow(handler.body).falls_through) {
                    merged = continues ? common_facts(std::move(merged),narrowed) : narrowed;
                    continues = true;
                }
            }
            narrowed = continues ? std::move(merged) : NullFacts{};
        } else if (s.kind == SyntaxStatementKind::catch_) {
            report(s.origin,"catch requires an owning try statement", "GNR2380");
        } else if (s.kind == SyntaxStatementKind::binding) {
            const auto expected = s.declared_type ? std::optional{resolve(*s.declared_type)} : std::nullopt;
            const auto actual = expression(s.expression, expected); if (actual == type_id("void")) report(s.origin, "A binding cannot contain void");
            if (expected && !assignable(*expected, actual)) report(s.origin, "Binding type mismatch");
            auto binding = symbol({ResolvedSymbolKind::local,s.name,s.name,expected.value_or(actual),invalid_id,s.immutable}); v.bindings_[id] = binding; bind(s.name,binding,s.origin);
        } else if (s.kind == SyntaxStatementKind::return_) {
            const auto actual = expression(s.expression, return_type == invalid_id ? std::nullopt : std::optional{return_type}); returned.push_back(actual);
            if (return_type != invalid_id && return_type != type_id("inferred") && !assignable(return_type,actual)) report(s.origin, "Return type mismatch", "GNR2214");
        } else if (s.kind == SyntaxStatementKind::break_ || s.kind == SyntaxStatementKind::continue_) { if (!loops) report(s.origin, "Loop control outside a loop"); }
        else if (s.kind == SyntaxStatementKind::if_) {
            if (expression(s.expression) != type_id("bool")) report(s.origin,"Condition must be bool");
            const auto previous = narrowed;
            refine_condition(s.expression, true);
            scopes.emplace_back(); statements(s.body); scopes.pop_back();
            auto body_facts = narrowed;
            narrowed = previous;
            refine_condition(s.expression, false);
            scopes.emplace_back(); statements(s.alternative); scopes.pop_back();
            const bool body_continues = block_flow(s.body).falls_through;
            const bool alternative_continues = block_flow(s.alternative).falls_through;
            if (body_continues && alternative_continues) narrowed = common_facts(std::move(body_facts), narrowed);
            else if (body_continues) narrowed = std::move(body_facts);
            else if (!alternative_continues) narrowed.clear();
        } else if (s.kind == SyntaxStatementKind::while_) {
            const auto previous = narrowed;
            NullFacts writes;
            statement_writes(s.body, writes);
            expression_writes(s.expression, {}, writes);
            invalidate_facts(writes);
            if (expression(s.expression) != type_id("bool")) report(s.origin,"Condition must be bool");
            refine_condition(s.expression, true);
            ++loops; scopes.emplace_back(); statements(s.body); scopes.pop_back(); --loops;
            narrowed = previous;
            invalidate_facts(writes);
        } else if (s.kind == SyntaxStatementKind::for_) {
            scopes.emplace_back(); statements(s.parts);
            const auto previous = narrowed;
            NullFacts body_writes;
            statement_writes(s.body, body_writes);
            auto writes = body_writes;
            statement_writes(s.alternative, writes);
            expression_writes(s.expression, {}, writes);
            invalidate_facts(writes);
            if (s.expression != invalid_id && expression(s.expression) != type_id("bool")) report(s.origin,"Loop condition must be bool");
            refine_condition(s.expression, true);
            const auto iteration_entry = narrowed;
            ++loops; scopes.emplace_back(); statements(s.body); scopes.pop_back();
            // continue also reaches the step, so body-only guards cannot
            // establish facts for it. Reassignments in the body can kill them.
            narrowed = iteration_entry;
            invalidate_facts(body_writes);
            statements(s.alternative); --loops; scopes.pop_back();
            narrowed = previous;
            invalidate_facts(writes);
        } else if (s.kind == SyntaxStatementKind::for_in) {
            const auto collection = expression(s.expression);
            const auto& range = type(collection);
            if (range.optional || (range.name != "List" && range.name != "Collection" && range.name != "Map")) {
                report(s.origin,"for-in requires a non-optional List, Collection or Map"); continue;
            }
            scopes.emplace_back(); auto binding = symbol({ResolvedSymbolKind::local,s.name,s.name,type(collection).arguments[0],invalid_id,true}); v.bindings_[id] = binding; bind(s.name,binding,s.origin);
            const auto previous = narrowed;
            NullFacts writes;
            statement_writes(s.body, writes);
            invalidate_facts(writes);
            ++loops; statements(s.body); --loops; scopes.pop_back();
            narrowed = previous;
            invalidate_facts(writes);
        } else if (s.kind == SyntaxStatementKind::block) { scopes.emplace_back(); statements(s.body); scopes.pop_back(); }
        else if (s.expression != invalid_id) expression(s.expression);
    }
}


} // namespace gungnir::language
