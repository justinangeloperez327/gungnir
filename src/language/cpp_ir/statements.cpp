#include "internal.hpp"

namespace gungnir::language {

auto CppIrLoweringRenderer::stmt(SyntaxId id) -> std::string {
    const auto& node = s.statements[id]; auto block = [&](const auto& body) { std::string result = "{\n"; for (auto child : body) result += stmt(child); return result + "}\n"; };
    switch (node.kind) {
    case SyntaxStatementKind::binding: { const auto& b = symbol(p.bindings()[id]); return (b.immutable ? "const " : "") + (p.types()[b.type].name == "Function" ? "auto" : type(b.type)) + " " + b.cpp_name + " = " + convert(expr(node.expression),b.type,p.expressions()[node.expression].type) + ";\n"; }
    case SyntaxStatementKind::expression: return expr(node.expression) + ";\n";
    case SyntaxStatementKind::return_: return std::string(async ? "co_return" : "return") + (node.expression == invalid_id ? "" : " " + (return_type == invalid_id ? expr(node.expression) : convert(expr(node.expression),return_type,p.expressions()[node.expression].type))) + ";\n";
    case SyntaxStatementKind::throw_:
        if (node.expression == invalid_id) return "std::rethrow_exception(" + node.name + ");\n";
        return "gungnir::language::runtime::raise_error(" + expr(node.expression) + "," + quote(node.origin.file) + "," + std::to_string(node.origin.line) + ");\n";
    case SyntaxStatementKind::try_: {
        const auto exception = "gnr_exception_" + std::to_string(id), done = "gnr_after_try_" + std::to_string(id);
        std::string result = "{\nstd::exception_ptr " + exception + ";\ntry {\n";
        for (auto child : node.body) result += stmt(child);
        result += "goto " + done + ";\n} catch (...) { " + exception + " = std::current_exception(); }\n";
        for (std::size_t i = 0; i < node.alternative.size(); ++i) {
            const auto handler_id = node.alternative[i]; const auto& handler = s.statements[handler_id];
            const auto& binding = symbol(p.bindings()[handler_id]);
            const auto caught = "gnr_caught_" + std::to_string(handler_id);
            result += std::string{i ? "else " : ""} + "if (auto " + caught + " = gungnir::language::runtime::catch_error<" + type(binding.type) + ">(" + exception + "); " + caught + ") {\nconst auto& " + binding.cpp_name + " = *" + caught + ";\n";
            for (auto child : handler.body) result += stmt(child);
            result += "}\n";
        }
        return result + "else { std::rethrow_exception(" + exception + "); }\n" + done + ":;\n" + (p.statement_terminates(id) ? "std::terminate();\n" : "") + "}\n";
    }
    case SyntaxStatementKind::catch_: throw std::logic_error("Catch outside try lowering");
    case SyntaxStatementKind::block: return block(node.body);
    case SyntaxStatementKind::if_: return "if (" + expr(node.expression) + ") " + block(node.body) + (node.alternative.empty() ? "" : "else " + block(node.alternative));
    case SyntaxStatementKind::while_: return "while (" + expr(node.expression) + ") " + block(node.body);
    case SyntaxStatementKind::for_in: return "for (const auto& " + node.name + " : " + iteration_range(node.expression) + ") " + block(node.body);
    case SyntaxStatementKind::for_: { std::string init; for (auto part : node.parts) init += stmt(part); std::string step; for (auto update : node.alternative) { if (!step.empty()) step += ','; step += expr(s.statements[update].expression); } return "{\n" + init + "for (;" + expr(node.expression) + ";" + step + ") " + block(node.body) + "}\n"; }
    case SyntaxStatementKind::break_: return "break;\n";
    case SyntaxStatementKind::continue_: return "continue;\n";
    }
    return {};
}

auto CppIrLoweringRenderer::lower_statement(
    CppIrProject& ir,
    SyntaxId id
) -> CppIrId {
    const auto& syntax = s.statements.at(id);

    CppIrStatement node;
    node.source = ir_source(syntax.origin);

    switch (syntax.kind) {
    case SyntaxStatementKind::binding: {
        const auto& binding = symbol(p.bindings().at(id));
        node.kind = CppIrStatementKind::binding;
        node.name = binding.cpp_name;
        node.type = CppIrType{
            p.types()[binding.type].name == "Function"
                ? "auto"
                : type(binding.type)
        };
        node.immutable = binding.immutable;
        node.expression = lower_conversion(
            ir,
            syntax.expression,
            binding.type
        );
        break;
    }
    case SyntaxStatementKind::expression:
        node.kind = CppIrStatementKind::expression;
        node.expression = lower_expression(
            ir,
            syntax.expression
        );
        break;
    case SyntaxStatementKind::return_:
        node.kind = async
            ? CppIrStatementKind::co_return_
            : CppIrStatementKind::return_;
        node.expression = return_type == invalid_id
            ? lower_expression(ir, syntax.expression)
            : lower_conversion(
                ir,
                syntax.expression,
                return_type
            );
        break;
    case SyntaxStatementKind::throw_:
        if (syntax.expression == invalid_id) { node.kind = CppIrStatementKind::rethrow_; node.name = syntax.name; break; }
        node.kind = CppIrStatementKind::throw_;
        node.expression = lower_expression(
            ir,
            syntax.expression
        );
        break;
    case SyntaxStatementKind::try_:
        node.kind = CppIrStatementKind::try_;
        node.terminates = p.statement_terminates(id);
        node.name = "gnr_exception_" + std::to_string(id);
        for (auto child : syntax.body) node.body.push_back(lower_statement(ir, child));
        for (auto handler : syntax.alternative) node.alternative.push_back(lower_statement(ir, handler));
        break;
    case SyntaxStatementKind::catch_: {
        node.kind = CppIrStatementKind::catch_;
        const auto& binding = symbol(p.bindings().at(id));
        node.name = binding.cpp_name; node.type = CppIrType{type(binding.type)};
        for (auto child : syntax.body) node.body.push_back(lower_statement(ir, child));
        break;
    }
    case SyntaxStatementKind::block:
        node.kind = CppIrStatementKind::block;
        for (auto child : syntax.body) {
            node.body.push_back(
                lower_statement(ir, child)
            );
        }
        break;
    case SyntaxStatementKind::if_:
        node.kind = CppIrStatementKind::if_;
        node.expression = lower_expression(
            ir,
            syntax.expression
        );
        for (auto child : syntax.body) {
            node.body.push_back(
                lower_statement(ir, child)
            );
        }
        for (auto child : syntax.alternative) {
            node.alternative.push_back(
                lower_statement(ir, child)
            );
        }
        break;
    case SyntaxStatementKind::while_:
        node.kind = CppIrStatementKind::while_;
        node.expression = lower_expression(
            ir,
            syntax.expression
        );
        for (auto child : syntax.body) {
            node.body.push_back(
                lower_statement(ir, child)
            );
        }
        break;
    case SyntaxStatementKind::for_in:
        node.kind = CppIrStatementKind::for_in;
        node.name = syntax.name;
        node.expression = lower_expression(
            ir,
            syntax.expression
        );
        if (p.types()[p.expressions()[syntax.expression].type].name == "Map") {
            CppIrExpression keys;
            keys.kind = CppIrExpressionKind::conversion;
            keys.spelling = iteration_range(syntax.expression);
            keys.type = CppIrType{"decltype(" + keys.spelling + ")"};
            keys.operands.push_back(node.expression);
            node.expression = ir.expressions.size();
            ir.expressions.push_back(std::move(keys));
        }
        for (auto child : syntax.body) {
            node.body.push_back(
                lower_statement(ir, child)
            );
        }
        break;
    case SyntaxStatementKind::for_:
        node.kind = CppIrStatementKind::for_;
        node.expression = lower_expression(
            ir,
            syntax.expression
        );
        for (auto child : syntax.parts) {
            node.parts.push_back(
                lower_statement(ir, child)
            );
        }
        for (auto child : syntax.alternative) {
            node.alternative.push_back(
                lower_statement(ir, child)
            );
        }
        for (auto child : syntax.body) {
            node.body.push_back(
                lower_statement(ir, child)
            );
        }
        break;
    case SyntaxStatementKind::break_:
        node.kind = CppIrStatementKind::break_;
        break;
    case SyntaxStatementKind::continue_:
        node.kind = CppIrStatementKind::continue_;
        break;
    }

    const auto result_id = ir.statements.size();
    ir.statements.push_back(std::move(node));
    return result_id;
}


} // namespace gungnir::language
