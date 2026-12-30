#include <Object/ValueLocation.h>
#include <StateTree/StateTreePropertyRefType.h>

// property ref가 가리키는 끝 값의 형식이다(Docs/Design/StateTree 8.7절).
namespace rocks {

StateTreePropertyRefType StateTreePropertyRefType::Of(const ValueLocation& location) noexcept {
    if (location.IsWholeValue()) {
        return StateTreePropertyRefType{};
    }

    if (location.Kind() == ValueKind::Array) {
        return StateTreePropertyRefType{ValueKind::Array, TypeId{}, location.ElementKind(),
                                        location.ElementTargetType()};
    }

    return StateTreePropertyRefType{location.Kind(), location.TargetType(), ValueKind::Opaque,
                                    TypeId{}};
}

} // namespace rocks
