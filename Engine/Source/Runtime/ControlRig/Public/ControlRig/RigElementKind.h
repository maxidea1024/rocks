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
    Curve,
    // 조립 rig의 모듈이 붙는 자리(18.3절). 부모가 하나다.
    Socket,
    // 모듈이 밖의 요소를 받는 이름(18.4절). 키에만 쓰고, 계층에는 이 종류의 요소가 없다.
    Connector
};

// 계층의 요소가 될 수 있는 종류의 수다. 번호가 이보다 작으면 된다.
inline constexpr uint32 RigElementKindCount = 5;

// 키에 쓸 수 있는 종류의 수다.
inline constexpr uint32 RigElementKeyKindCount = 6;

constexpr bool HasRigTransform(RigElementKind kind) noexcept {
    return kind != RigElementKind::Curve && kind != RigElementKind::Connector;
}

// 부모를 여럿 갖고 실행 중에 바꿀 수 있는지다.
constexpr bool HasRigParentWeights(RigElementKind kind) noexcept {
    return kind == RigElementKind::Pivot || kind == RigElementKind::Control;
}

} // namespace rocks
