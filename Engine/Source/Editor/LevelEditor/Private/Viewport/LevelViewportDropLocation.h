#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorViewportCamera.h>

namespace rocks::editor {

// viewport에 놓은 픽셀의 월드 위치(cm)다(Docs/Design/RocksStrata 42.10절 4 — UE
// FActorPositioning::TraceWorldForPosition). camera와 viewSize는 depth를 잰 프레임의 것이다.
//
// - depth가 있으면 그 픽셀에 그려진 것의 자리다. 앞 방향 거리(EditorPickResult::sceneDepth)다.
// - depth가 없으면 닿은 것이 없다. 원근은 커서 광선 쪽으로 LevelViewportBackgroundDropDistance,
// 직교는
//   카메라 위치를 지나는 view 평면 위다.
// - viewSize가 비었거나 카메라 값이 유한하지 않으면 투영할 수 없어 화면 가운데
//   자리(LevelViewportPlacementLocation)다.
//
// 사용 예(picking 결과):
//   const Vec3d at = LevelViewportDropLocation(camera, size, pixel,
//                                              result.depthValid ?
//                                              Optional<float>(result.sceneDepth)
//                                                                : Optional<float>());
Vec3d LevelViewportDropLocation(const EditorViewportCamera& camera, IntVec2 viewSize, IntVec2 pixel,
                                const Optional<float>& depth) noexcept;

} // namespace rocks::editor
