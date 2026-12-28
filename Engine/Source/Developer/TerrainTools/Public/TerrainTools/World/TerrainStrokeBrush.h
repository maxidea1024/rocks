#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <TerrainTools/Brush/TerrainBrushImage.h>
#include <TerrainTools/Brush/TerrainBrushImageValues.h>
#include <TerrainTools/Brush/TerrainBrushKind.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/Brush/TerrainBrushValues.h>
#include <TerrainTools/Brush/TerrainCircleBrush.h>
#include <TerrainTools/Brush/TerrainImagePlacement.h>
#include <TerrainTools/Region/TerrainRegionBox.h>
#include <TerrainTools/World/TerrainBrushSpace.h>

namespace rocks {

// 도구가 쓰는 붓 하나다(Docs/Design/Terrain 8.9.4절). 붓 종류마다의 값을 같은 모양
// (TerrainBrushValues)으로 바꾼다. 원의 크기와 감쇠는 도구마다 설정이 다르므로 부르는 쪽이 준다.
//
// 사용 예:
//   TerrainStrokeBrush brush;
//   brush.kind = TerrainBrushKind::Alpha;
//   brush.image = image;
//   brush.strokeAngle = direction.Angle();
//   auto changed = stroke.Apply(world, values, brush, positions, seconds, sink);
struct ROCKS_TERRAINTOOLS_API TerrainStrokeBrush {
    TerrainBrushKind kind = TerrainBrushKind::Circle;
    // Alpha와 Pattern의 그림이다. 다른 붓은 보지 않는다.
    SharedPtr<const TerrainBrushImage> image;
    TerrainBrushImageValues imageValues;
    // 포인터를 따라 도는 각도(라디안)다. Alpha 붓이 imageValues.followsStroke일 때 쓴다.
    double strokeAngle = 0.0;
    // Component 붓의 한 변 component 수다.
    int32 componentSize = 1;
    // Component 붓이 이웃 component와 나누어 가진 바깥 정점 줄까지 고친다.
    bool includesBorder = true;
    // Region 붓이 덮는 상자다. 다른 붓은 보지 않는다.
    Optional<TerrainRegionBox> region;
    // Region 붓의 가장자리를 원의 감쇠만큼 줄인다.
    bool smoothsRegion = false;

    static constexpr bool UsesImage(TerrainBrushKind kind) noexcept {
        return kind == TerrainBrushKind::Alpha || kind == TerrainBrushKind::Pattern;
    }

    // 정점마다의 값을 out에 쓴다. 덮는 정점이 없으면 out은 빈다.
    // - Circle: circle 그대로다. Component: circle을 보지 않는다. 둘 다 모든 자리를 합친다.
    // - Alpha: 마지막 자리에 반경 circle.radius의 원에 맞춰 찍는다. 감쇠와 모양은 보지 않는다.
    // - Region: 상자 안이 1이다. 자리는 보지 않는다. smoothsRegion이면 circle.falloff만 쓴다.
    // - Pattern: 마지막 자리의 원(모양은 늘 Smooth) × 그림이다.
    // 오류: 유한하지 않은 자리, 유효하지 않은 원이나 그림 설정, 그림이 없는 Alpha와 Pattern,
    // 상자가 없거나 유효하지 않은 Region, 1보다 작은 componentSize는 InvalidArgument, 할당 실패
    // OutOfMemory.
    Result<void> Evaluate(const TerrainCircleBrush& circle,
                          Span<const TerrainBrushPosition> positions,
                          const TerrainBrushSpace& space, TerrainBrushValues& out) const noexcept;

    // Alpha와 Pattern의 그림이 center(정점 좌표)와 반경 radius(정점)에서 놓이는 자리다. Evaluate와
    // 화면 표시가 같은 값을 쓴다. 오류: 그림을 쓰지 않는 붓, 없는 그림, 유효하지 않은 값, scale이
    // 0인 지형은 InvalidArgument.
    Result<TerrainImagePlacement> PlaceImage(const Vec2d& center, double radius,
                                             const TerrainBrushSpace& space) const noexcept;

private:
    Result<void> EvaluateImage(const TerrainCircleBrush& circle, const TerrainBrushPosition& last,
                               const TerrainBrushSpace& space,
                               TerrainBrushValues& out) const noexcept;
    Result<void> EvaluateComponents(Span<const TerrainBrushPosition> positions,
                                    const TerrainBrushSpace& space,
                                    TerrainBrushValues& out) const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
