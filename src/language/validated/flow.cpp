#include "internal.hpp"

namespace gungnir::language {

auto ValidationEngine::error_type(TypeId id) const -> bool {
    static const std::unordered_set<std::string> names{"Error","HttpError","ModelNotFoundError","ValidationError","AuthenticationError","AuthorizationError","DatabaseError"};
    return !type(id).optional && names.contains(type(id).name);
}

auto ValidationEngine::statement_flow(SyntaxId id) const -> FlowResult {
    const auto& statement = v.syntax_.statements[id];
    switch (statement.kind) {
    case SyntaxStatementKind::return_:
        return {false, true, false, false, false};
    case SyntaxStatementKind::throw_:
        return {false, false, true, false, false};
    case SyntaxStatementKind::expression:
        if (statement.expression != invalid_id && v.expressions_[statement.expression].symbol != invalid_id &&
            v.symbols_[v.expressions_[statement.expression].symbol].cpp_name == "gungnir::language::runtime::abort_request")
            return {false, false, true, false, false};
        return {};
    case SyntaxStatementKind::break_:
        return {false, false, false, true, false};
    case SyntaxStatementKind::continue_:
        return {false, false, false, false, true};
    case SyntaxStatementKind::block:
    case SyntaxStatementKind::catch_:
        return block_flow(statement.body);
    case SyntaxStatementKind::try_: {
        auto result = block_flow(statement.body);
        for (auto handler : statement.alternative) {
            const auto flow = block_flow(v.syntax_.statements[handler].body);
            result.falls_through |= flow.falls_through;
            result.returns |= flow.returns; result.throws |= flow.throws;
            result.breaks |= flow.breaks; result.continues |= flow.continues;
        }
        return result;
    }
    case SyntaxStatementKind::if_: {
        const auto body = block_flow(statement.body);
        const auto alternative = statement.alternative.empty()
            ? FlowResult{}
            : block_flow(statement.alternative);
        return {
            body.falls_through || alternative.falls_through,
            body.returns || alternative.returns,
            body.throws || alternative.throws,
            body.breaks || alternative.breaks,
            body.continues || alternative.continues
        };
    }
    case SyntaxStatementKind::while_:
    case SyntaxStatementKind::for_:
    case SyntaxStatementKind::for_in: {
        // Loops are conservatively assumed to be able to finish. Return
        // and throw paths remain visible to callers, while loop-local
        // break/continue are consumed by the loop itself.
        const auto body = block_flow(statement.body);
        return {true, body.returns, body.throws, false, false};
    }
    default:
        return {};
    }
}

auto ValidationEngine::block_flow(const std::vector<SyntaxId>& body) const -> FlowResult {
    FlowResult result;
    for (const auto id : body) {
        if (!result.falls_through) break;
        const auto next = statement_flow(id);
        result.returns = result.returns || next.returns;
        result.throws = result.throws || next.throws;
        result.breaks = result.breaks || next.breaks;
        result.continues = result.continues || next.continues;
        result.falls_through = next.falls_through;
    }
    return result;
}

auto ValidationEngine::common_facts(NullFacts left, const NullFacts& right) -> NullFacts {
    std::erase_if(left, [&](SymbolId id) { return !right.contains(id); });
    return left;
}

auto ValidationEngine::refine_condition(SyntaxId id, bool truth) -> void {
    if (id == invalid_id) return;
    const auto& condition = v.syntax_.expressions[id];
    if (condition.kind != SyntaxExpressionKind::binary ||
        (condition.text != "==" && condition.text != "!=")) return;
    const auto left = condition.operands[0], right = condition.operands[1];
    const auto candidate = v.syntax_.expressions[left].literal_type == "null"
        ? right : v.syntax_.expressions[right].literal_type == "null" ? left : invalid_id;
    if (candidate == invalid_id ||
        v.syntax_.expressions[candidate].kind != SyntaxExpressionKind::name) return;
    const auto symbol = v.expressions_[candidate].symbol;
    if (symbol == invalid_id || !type(v.symbols_[symbol].type).optional) return;
    if ((condition.text == "!=") == truth) narrowed.insert(symbol);
    else narrowed.erase(symbol);
}

auto ValidationEngine::existing_binding(const std::string& name) const -> SymbolId {
    for (auto scope = scopes.rbegin(); scope != scopes.rend(); ++scope) {
        if (const auto found = scope->find(name); found != scope->end()) return found->second;
    }
    if (current_owner != invalid_id) {
        const auto found = members.find(std::to_string(current_owner) + ":" + name);
        if (found != members.end()) return found->second;
    }
    return invalid_id;
}

auto ValidationEngine::expression_writes(SyntaxId id, const std::unordered_set<std::string>& shadowed, NullFacts& writes) const -> void {
    if (id == invalid_id) return;
    const auto& expression = v.syntax_.expressions[id];
    // Value-capture bodies execute separately and cannot write outer locals.
    if (expression.kind == SyntaxExpressionKind::lambda) return;
    if (expression.kind == SyntaxExpressionKind::binary && expression.text == "=") {
        const auto& target = v.syntax_.expressions[expression.operands[0]];
        if (target.kind == SyntaxExpressionKind::name && !shadowed.contains(target.text)) {
            const auto symbol = existing_binding(target.text);
            if (symbol != invalid_id) writes.insert(symbol);
        }
    }
    for (auto operand : expression.operands) expression_writes(operand, shadowed, writes);
}

auto ValidationEngine::statement_writes(const std::vector<SyntaxId>& body, NullFacts& writes,
                      std::unordered_set<std::string> shadowed) const -> void {
    for (auto id : body) {
        const auto& statement = v.syntax_.statements[id];
        auto nested = shadowed;
        if (statement.kind == SyntaxStatementKind::for_) {
            statement_writes(statement.parts, writes, nested);
            for (auto part : statement.parts) {
                const auto& initial = v.syntax_.statements[part];
                if (initial.kind == SyntaxStatementKind::binding) nested.insert(initial.name);
            }
        }
        expression_writes(statement.expression, nested, writes);
        if (statement.kind == SyntaxStatementKind::binding) shadowed.insert(statement.name);
        if (statement.kind == SyntaxStatementKind::for_in) nested.insert(statement.name);
        if (statement.kind == SyntaxStatementKind::catch_) nested.insert(statement.name);
        statement_writes(statement.body, writes, nested);
        statement_writes(statement.alternative, writes, nested);
    }
}

auto ValidationEngine::invalidate_facts(const NullFacts& writes) -> void {
    for (auto symbol : writes) narrowed.erase(symbol);
}


} // namespace gungnir::language
