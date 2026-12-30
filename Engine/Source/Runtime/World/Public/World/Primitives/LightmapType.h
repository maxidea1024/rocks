#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// primitive가 미리 계산한 조명을 어떻게 받는지다(UE ELightmapType — Docs/Design/Ignis 4.2·11.4절).
// - Default: Static은 라이트맵, Stationary·Movable은 볼륨 라이트맵을 받는다.
// - ForceSurface: Stationary·Movable이어도 라이트맵을 굽고 받는다(UE HasStaticLighting —
//   PrimitiveComponent.cpp:506).
// - ForceVolumetric: Static이어도 라이트맵 없이 볼륨 라이트맵을 받는다(굽기의 가림·반사에는
//   참여한다).
// 런타임 렌더러 정책 선택이 읽으므로 EditorOnly가 아니다.
ROCKS_ENUM()
enum class LightmapType : uint8 {
    Default,
    ForceSurface,
    ForceVolumetric
};

} // namespace rocks
