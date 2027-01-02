#pragma once

#include <Core/Math/Vector3.h>
#include <EditorViewport/EditorViewportCamera.h>

namespace rocks::editor {

// 새 Actor를 놓는 카메라 앞 거리(cm)다(UE GetActorPositionInFrontOfCamera — 기본 원기둥 반경 50
// cm + ULevelEditorViewportSettings::BackgroundDropDistance 기본 768). 놓기 전이라 Actor 원기둥이
// 없어 기본 반경을 쓴다.
inline constexpr double LevelViewportPlacementCylinderRadius = 50.0;
inline constexpr double LevelViewportBackgroundDropDistance = 768.0;
inline constexpr double LevelViewportPlacementDistance =
    LevelViewportPlacementCylinderRadius + LevelViewportBackgroundDropDistance;

// 레벨 viewport 카메라로 정한 배치 위치다(Docs/Design/RocksStrata 37.12절 8 — picking 없이 UE 화면
// 가운데 배치). 원근은 카메라 위치 + 앞 × LevelViewportPlacementDistance, 직교는 직교 카메라
// 위치(화면 가운데)다.
//
// 사용 예:
//   EditorViewportCamera camera;   // 기본 원근 (0, 1024, 512), (-15, -90, 0)
//   const Vec3d at = LevelViewportPlacementLocation(camera);   // 818 cm 앞
Vec3d LevelViewportPlacementLocation(const EditorViewportCamera& camera) noexcept;

} // namespace rocks::editor
