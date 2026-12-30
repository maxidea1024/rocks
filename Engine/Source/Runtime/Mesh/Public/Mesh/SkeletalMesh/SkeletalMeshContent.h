#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스킨 메시를 파일에서 다시 읽을 때 바꾸는 내용이다(Docs/Design/MeshEditor 11장, UE
// EInterchangeSkeletalMeshContentType).
ROCKS_ENUM()
enum class SkeletalMeshContent : uint8 {
    // 형상과 스킨 가중치다.
    All,
    // 형상만이다. 가중치는 옛 메시의 것을 옮긴다.
    Geometry,
    // 본과 스킨 가중치만이다. 형상은 그대로다.
    SkinWeights,
};

} // namespace rocks
