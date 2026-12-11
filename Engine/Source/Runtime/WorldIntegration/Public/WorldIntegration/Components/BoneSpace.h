#pragma once

#include <Base/Types.h>

namespace rocks {

// PoseableMeshComponent 본 변환을 읽고 쓰는 좌표계다(Docs/Design/EngineRuntime 38.11절, UE
// EBoneSpaces).
enum class BoneSpace : uint8 {
    // 월드다.
    World = 0,
    // 컴포넌트 기준이다.
    Component = 1
};

} // namespace rocks
