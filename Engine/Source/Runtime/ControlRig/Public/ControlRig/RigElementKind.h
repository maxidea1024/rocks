#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// rig 계층의 요소가 무엇인지다(Docs/Design/ControlRig 2.1절).
ROCKS_ENUM(ScriptType)
enum class RigElementKind : uint8 {
    // 스켈레톤의 본 또는 rig가 더한 본. 부모가 하나다.
    Bone,
    // 자리만 있는 요소. 묶거나 기준으로 쓴다. 부모가 여럿일 수 있다(UE Null).
    Pivot,
    // 사람이나 게임이 값을 넣는 손잡이. 부모가 여럿일 수 있다.
    Control,
    // 수 하나. 변환과 부모가 없다.
    Curve
};

inline constexpr uint32 RigElementKindCount = 4;

constexpr bool HasRigTransform(RigElementKind kind) noexcept {
    return kind != RigElementKind::Curve;
}

// 부모를 여럿 갖고 실행 중에 바꿀 수 있는지다.
constexpr bool HasRigParentWeights(RigElementKind kind) noexcept {
    return kind == RigElementKind::Pivot || kind == RigElementKind::Control;
}

} // namespace rocks
