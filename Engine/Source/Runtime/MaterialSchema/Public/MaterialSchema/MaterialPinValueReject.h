#pragma once

#include <Base/Types.h>

// 머티리얼 핀 값 편집이 값을 받지 않은 사유다(Docs/Design/NodeGraph 11.4.7절 GD-V57 — schema
// EncodePinValue가 nodegraph::GraphPinValueReject::reasonCode에 담고 PinValueRejectMessage가 영어
// 문구를 준다).
namespace rocks::material {

// 정수 핀 값의 절댓값 상한이다(성분은 float로 담겨 2^24까지 정확하다 — MaterialPinValue).
inline constexpr int64 MaterialPinIntegerLimit = 16777216;

enum class MaterialPinValueReject : uint32 {
    None = 0,
    // 성분이 float 범위를 넘는다.
    FloatOutOfRange = 1,
    // 정수 값의 절댓값이 MaterialPinIntegerLimit를 넘는다.
    IntegerOutOfRange = 2
};

} // namespace rocks::material
