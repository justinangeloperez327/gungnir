#include "internal.hpp"

namespace gungnir::language {

ValidationResult ProgramValidator::validate(SyntaxProject project, const CompilerOptions& options) const {
    return ValidationEngine{std::move(project),options}.run();
}
} // namespace gungnir::language
