#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 스킨 메시 섹션이 마스크로 읽는 정점 색 채널이다(Docs/Design/MeshAnimationAssets 4.4절, UE
// ESkinVertexColorChannel — SkeletalMeshTypes.h).
namespace rocks {

// 정점 색 채널이다(값은 UE와 같다 — None은 UE처럼 Alpha 자리다).
ROCKS_ENUM()
enum class SkinVertexColorChannel : uint8 {
    Red = 0,
    Green = 1,
    Blue = 2,
    // 마스크를 쓰지 않는다.
    None = 3
};

} // namespace rocks
