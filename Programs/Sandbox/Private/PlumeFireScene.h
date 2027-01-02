#pragma once

#include "PlumeSpritesScene.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace sandbox {

// plume-fire 장면(Docs/Design/Plume/10-Renderers/10.22-FireShowcase.ko.md)의 모닥불 시스템이다.
// 이미터 셋(연기·불꽃·불티)이고 id는 다시 저장해도 바뀌지 않는다.
inline constexpr PlumeSpritesSystem PlumeFireSystem = {
    rocks::AssetId{rocks::Guid{PlumeSpritesIdHigh, 16}}, "/Game/Plume/PS_Campfire", true, 3};

// ---- 배치(UE 좌표 — X 앞, Y 오른쪽, Z 위, cm) ----

// 불은 원점 위 Z 20이다.
inline constexpr double PlumeFireEffectZ = 20.0;

// 카메라(PlayerStart, view 태그 PlumeSpritesViewTag)는 −X에서 +X를 본다(PlayerStart는 yaw만 쓴다).
inline constexpr double PlumeFireCameraX = -420.0;
inline constexpr double PlumeFireCameraZ = 110.0;

// 어두운 unlit 바닥(SM_Cube 한 변 100 cm × 배율, Z −5)과 뒤 벽(X 600)이다.
inline constexpr rocks::StringView PlumeFireBackdropMaterialPath = "/Game/Materials/M_UnlitNight";
inline constexpr double PlumeFireFloorZ = -5.0;
inline constexpr double PlumeFireFloorScaleXY = 40.0;
inline constexpr double PlumeFireFloorScaleZ = 0.1;
inline constexpr double PlumeFireWallX = 600.0;
inline constexpr double PlumeFireWallZ = 550.0;
inline constexpr double PlumeFireWallScaleX = 0.1;
inline constexpr double PlumeFireWallScaleY = 24.0;
inline constexpr double PlumeFireWallScaleZ = 12.0;

} // namespace sandbox
