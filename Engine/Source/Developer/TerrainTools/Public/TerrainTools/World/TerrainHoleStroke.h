#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/Paint/TerrainPaintingRestriction.h>

namespace rocks {

class TerrainChangeSink;
class World;
struct TerrainSculptValues;
struct TerrainStrokeBrush;

// 지형에 구멍을 내고 메우는 붓이다(Docs/Design/Terrain 8.9.6절 — UE FLandscapeToolVisibility).
// 붓 값이 0보다 큰 정점은 모두 구멍이 되거나 메워진다. 세기와 감쇠는 정도를 바꾸지 않는다. 다른 칠
// layer는 그대로다.
//
// 바꾼 값은 sink가 기록하고 병합은 예약만 한다. 구멍은 병합한 뒤에 보인다.
//
// 사용 예:
//   const TerrainHoleStroke stroke(terrainGuid, layerGuid);
//   const TerrainBrushPosition pressed[] = {{Vec2d(120.5, 64.0)}};          // 구멍
//   auto changed = stroke.Apply(world, values, TerrainPaintingRestriction::None,
//                               TerrainStrokeBrush{}, pressed, sink);
//
// 게임 스레드 전용이다.
class ROCKS_TERRAINTOOLS_API TerrainHoleStroke final {
public:
    TerrainHoleStroke(const Guid& terrainGuid, const Guid& layerGuid) noexcept
        : terrainGuid_(terrainGuid), layerGuid_(layerGuid) {
    }

    // positions에 한 번 적용한다. 마지막 자리의 isInverted가 참이면 메운다. values에서 붓의 크기와
    // 감쇠, 선택 영역을 쓴다. restriction이 막은 component에는 뚫지도 메우지도 않는다. 결과와
    // 오류는 TerrainSculptStroke::Apply와 같다.
    Result<IntRect> Apply(World& world, const TerrainSculptValues& values,
                          TerrainPaintingRestriction restriction, const TerrainStrokeBrush& brush,
                          Span<const TerrainBrushPosition> positions,
                          TerrainChangeSink& sink) const noexcept;

    // 같은 인자의 Apply가 고칠 수 있는 정점을 가진 component를 행 우선 순서로 out에 담는다(먼저
    // 비운다). 이미 구멍인지는 보지 않는다. layer도 보지 않는다. 오류(out은 빈다): 유효하지 않은
    // 설정, 자리, 붓 InvalidArgument, 지형이 없으면 NotFound, 할당 실패 OutOfMemory.
    Result<void> FindComponents(World& world, const TerrainSculptValues& values,
                                const TerrainStrokeBrush& brush,
                                Span<const TerrainBrushPosition> positions,
                                Array<ObjectHandle>& out) const noexcept;

private:
    Guid terrainGuid_{};
    Guid layerGuid_{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
