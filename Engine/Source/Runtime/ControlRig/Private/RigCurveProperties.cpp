#include <ControlRig/RigChainWaveProperties.h>
#include <ControlRig/RigCurveProperties.h>

namespace rocks {

namespace {

// (0, 0)에서 (1, 1)까지의 직선으로 한다. 키 하나만 있으면 상수가 된다. TrySetKeys는 둘을 함께
// 넣거나 넣지 않는다.
void MakeLine(TangentCurve& curve) noexcept {
    TangentCurveKey keys[2];
    keys[1].time = 1.0f;
    keys[1].value = 1.0f;
    (void)curve.TrySetKeys(keys);
}

} // namespace

RigCurveProperties::RigCurveProperties(Allocator& allocator) noexcept : curve(allocator) {
    MakeLine(curve);
}

RigChainWaveProperties::RigChainWaveProperties(Allocator& allocator) noexcept : curve(allocator) {
    MakeLine(curve);
}

} // namespace rocks
