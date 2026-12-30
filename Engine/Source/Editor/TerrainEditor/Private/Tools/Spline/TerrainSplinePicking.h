#pragma once

#include "TerrainSplineHit.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;
struct TerrainSplineIconStyle;

namespace editor {

class EditorViewportProjection;

} // namespace editor

// 화면에서 지형 spline의 점과 segment를 고른다(Docs/Design/Terrain 8.12.5절). world의 모든 지형을
// 본다. 점의 그림과 자리, 그린 세 선, 좌우 선 사이의 면의 차례고, 같은 차례면 카메라에 가까운
// 것이다. 숨긴 component와, 지형에 가린 면은 고르지 않는다.
//
// 사용 예:
//   if (const auto hit = TerrainSplinePicking::Find(world, projection, pixel, icon)) { ... }
//
// 게임 스레드 전용이다.
struct TerrainSplinePicking {
    // 이 거리(물리 픽셀) 안이면 점이나 선을 누른 것이다.
    static constexpr double PointPixels = 8.0;
    static constexpr double LinePixels = 5.0;

    // pixel에 있는 것이다. 없으면 비어 있다. icon은 화면에 그린 점의 그림이다. 읽지 못한 지형은
    // Warning을 남기고 건너뛴다.
    static Optional<TerrainSplineHit> Find(World& world,
                                           const editor::EditorViewportProjection& projection,
                                           const Vec2d& pixel,
                                           const TerrainSplineIconStyle& icon) noexcept;

    // component가 spline이 만든 메시(TerrainSplineMeshesActor의 것)면 그것을 만든 점이나
    // segment다. 아니거나, 만든 것이 방금 없어졌으면 비어 있다. null도 된다.
    static Optional<TerrainSplineHit> FindOfMesh(World& world, ObjectHandle component) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
