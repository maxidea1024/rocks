#include <ControlRig/RigCurveProperties.h>

namespace rocks {

RigCurveProperties::RigCurveProperties(Allocator& allocator) noexcept : curve(allocator) {
    // 키 하나만 있으면 상수가 된다. TrySetKeys는 둘을 함께 넣거나 넣지 않는다.
    TangentCurveKey keys[2];
    keys[1].time = 1.0f;
    keys[1].value = 1.0f;
    (void)curve.TrySetKeys(keys);
}

} // namespace rocks
