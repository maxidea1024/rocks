#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/Primitives/LightmapType.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::bake_extract {

// 라이트맵 해상도의 상한이다(UE StaticMesh lightMapResolution Max).
inline constexpr int32 MaxLightmapResolution = 4096;

// 정적 표면에 텍스처 라이트맵을 굽는 설정인지다(볼륨 강제 아님, 해상도 1–4096). 추출과 편집기의
// "다시 구워야 함" 표시(14.16.7절)가 같은 규칙을 쓴다.
bool CanReceiveLightmap(LightmapType type, bool forceVolumeLightmapsOnly,
                        int32 resolution) noexcept;

// 굽기가 정적 표면으로 넣는 메시 컴포넌트의 라이트맵 설정이다.
struct LightmapReceiver {
    // 빈 값이면 정적 표면이 아니다(메시 없음, 숨김, Movable, ISM, 정적 메시 아님).
    AssetId mesh;
    LightmapType type = LightmapType::Default;
    bool overridesResolution = false;
    int32 overriddenResolution = 0;
};

// actor에 속한 component의 값이다. 정적 표면이 아니면 mesh가 비어 있다.
LightmapReceiver ReadLightmapReceiver(World& world, ObjectHandle actor,
                                      ObjectHandle component) noexcept;

} // namespace rocks::bake_extract
