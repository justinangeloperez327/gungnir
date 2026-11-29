#include "internal.hpp"

namespace gungnir::language {

auto CppIrLoweringRenderer::lower_functions(CppIrProject& ir) -> void {
    std::vector<std::size_t> unit_for_module(
        s.modules.size(),
        invalid_id
    );

    for (auto module : p.module_order()) {
        unit_for_module[module] = ir.units.size();
        ir.units.push_back(CppIrUnit{
            s.modules[module].name,
            {}
        });
    }

    for (
        std::size_t declaration_id = 0;
        declaration_id < s.declarations.size();
        ++declaration_id
    ) {
        const auto& declaration =
            s.declarations[declaration_id];
        const auto& declaration_resolution =
            p.declarations()[declaration_id];

        for (
            std::size_t method_id = 0;
            method_id < declaration.methods.size();
            ++method_id
        ) {
            const auto& method =
                declaration.methods[method_id];
            const auto& method_resolution =
                declaration_resolution.methods[method_id];
            const auto& callable =
                symbol(method_resolution.symbol);

            CppIrFunction function;
            function.module =
                s.modules[declaration.module].name;
            function.owner =
                declaration.kind == DeclarationKind::function
                    ? std::string{}
                    : declaration.name;
            function.name = method.name;
            function.result = CppIrType{
                result(method, method_resolution)
            };
            function.coroutine = method.asynchronous;
            function.const_receiver = declaration.kind == DeclarationKind::model && appended(declaration, method.name);
            function.line_directive = lines;
            function.source = ir_source(method.origin);

            for (
                std::size_t parameter_id = 0;
                parameter_id < method.parameters.size();
                ++parameter_id
            ) {
                const auto parameter_type =
                    callable.parameters[parameter_id];
                function.parameters.push_back(
                    CppIrParameter{
                        CppIrType{type(parameter_type)},
                        method.parameters[parameter_id].name,
                        p.types()[parameter_type].name ==
                            "Request",
                        invalid_cpp_ir_id
                    }
                );
            }

            const auto saved_async = async;
            const auto saved_return = return_type;
            const auto saved_captured = captured;

            async = method.asynchronous;
            return_type = callable.type;
            captured.clear();

            for (auto statement : method.body) {
                function.body.push_back(
                    lower_statement(ir, statement)
                );
            }

            if (
                method.asynchronous &&
                type(callable.type) == "void"
            ) {
                CppIrStatement terminal;
                terminal.kind =
                    CppIrStatementKind::co_return_;
                terminal.source =
                    ir_source(method.origin);
                const auto terminal_id =
                    ir.statements.size();
                ir.statements.push_back(
                    std::move(terminal)
                );
                function.body.push_back(terminal_id);
            }

            async = saved_async;
            return_type = saved_return;
            captured = saved_captured;

            const auto function_id =
                ir.functions.size();
            ir.functions.push_back(
                std::move(function)
            );

            const auto unit =
                unit_for_module[
                    declaration.module
                ];
            if (unit != invalid_id) {
                ir.units[unit].functions.push_back(
                    function_id
                );
            }
        }
    }
}

auto CppIrLoweringRenderer::lower_routes(CppIrProject& ir) -> void {
    for (auto module : p.module_order()) {
        if (s.modules[module].routes.empty()) continue;
        CppIrFunction function;
        function.module = s.modules[module].name; function.name = "gnr_register_routes";
        function.result = {"void"}; function.source = ir_source(s.modules[module].origin); function.line_directive = lines;
        function.parameters.push_back({{"gungnir::Application"},"app",true});
        for (const auto& route : p.routes()) {
            if (route.module != module) continue;
            CppIrRoute node; node.path = route.path; node.name = route.name;
            node.controller = {symbol(route.controller).cpp_name}; node.action = symbol(route.action).cpp_name;
            static const std::unordered_map<std::string,CppIrRouteMethod> methods{
                {"get",CppIrRouteMethod::get},{"post",CppIrRouteMethod::post},{"put",CppIrRouteMethod::put},{"patch",CppIrRouteMethod::patch},
                {"delete",CppIrRouteMethod::delete_},{"options",CppIrRouteMethod::options},{"head",CppIrRouteMethod::head},{"fallback",CppIrRouteMethod::fallback}};
            node.method = methods.at(route.method);
            const auto& action = symbol(route.action);
            for (std::size_t i = 0; i < route.parameters.size(); ++i) {
                const auto parameter = action.parameters[i];
                bool model = false;
                for (std::size_t d = 0; d < s.declarations.size(); ++d)
                    model |= s.declarations[d].kind == DeclarationKind::model && symbol(p.declarations()[d].symbol).type == parameter;
                node.parameters.push_back({{type(parameter)},route.parameters[i],p.types()[parameter].name == "Request" ? CppIrRouteBinding::request : model ? CppIrRouteBinding::model : CppIrRouteBinding::scalar});
            }
            for (const auto& middleware : route.middleware) node.middleware.push_back({{middleware.type == invalid_id ? "" : symbol(middleware.type).cpp_name},middleware.alias});
            for (const auto& constraint : route.constraints) node.constraints.push_back({constraint.parameter,constraint.expression});
            CppIrStatement statement; statement.kind = CppIrStatementKind::route_registration; statement.source = ir_source(route.origin); statement.route = ir.routes.size();
            ir.routes.push_back(std::move(node)); function.body.push_back(ir.statements.size()); ir.statements.push_back(std::move(statement));
        }
        const auto function_id = ir.functions.size(); ir.functions.push_back(std::move(function));
        for (auto& unit : ir.units) if (unit.module == s.modules[module].name) unit.functions.push_back(function_id);
    }
}

auto CppIrLoweringRenderer::lower_structural_functions(CppIrProject& ir) -> void {
    lower_functions(ir);
    lower_routes(ir);
}


} // namespace gungnir::language
