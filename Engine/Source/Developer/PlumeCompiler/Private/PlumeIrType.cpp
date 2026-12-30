#include <PlumeCompiler/PlumeIrType.h>

namespace rocks {

StringView PlumeIrTypeName(PlumeIrType type) noexcept {
    switch (type) {
    case PlumeIrType::Float:
        return "float";
    case PlumeIrType::Int:
        return "int";
    case PlumeIrType::Bool:
        return "bool";
    }

    return "float";
}

} // namespace rocks
