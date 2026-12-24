#include <Plume/PlumeAttributeBinding.h>

#include <Platform/Fatal.h>

namespace rocks {

PlumeAttributeBinding::PlumeAttributeBinding(Allocator& allocator, StringView root,
                                             StringView typeName) noexcept
    : rootName(allocator), type(allocator) {
    if (!rootName.TryAssign(root) || !type.TryAssign(typeName)) {
        platform::Fatal("PlumeAttributeBinding default name could not be allocated");
    }
}

} // namespace rocks
