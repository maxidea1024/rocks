#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/Sculpt/TerrainFlattenTarget.h>
#include <TerrainTools/World/TerrainSculptTool.h>
#include <TerrainTools/World/TerrainSculptValues.h>

namespace rocks {

class TerrainChangeSink;
class TerrainLayerHardnessSource;
class TerrainWorldEdit;
class World;
struct TerrainBrushSpace;
struct TerrainBrushValues;
struct TerrainHeightGrid;
struct TerrainStrokeBrush;

// 붓 도구를 누른 채 끄는 동작 하나다(Docs/Design/Terrain 8.9.2절과 8.9.5절 — UE
// FLandscapeToolStrokeSculpt, Erase, Smooth, Flatten, Noise, Erosion, HydraErosion). 포인터가
// 지나간 자리를 받아 World에 놓인 지형의 edit layer 하나를 고친다.
//
// 바꾼 값은 sink가 기록하고 병합은 예약만 한다. 병합 처리(TerrainWorldMerge::Process)와 undo 묶음은
// 부르는 쪽이 한다.
//
// 사용 예:
//   TerrainSculptStroke stroke(TerrainSculptTool::Smooth, terrainGuid, layerGuid);
//   const TerrainBrushPosition pressed[] = {{Vec2d(120.5, 64.0)}};
//   auto changed = stroke.Apply(world, values, TerrainStrokeBrush{}, pressed, seconds, sink);
//   // 포인터가 움직이면 모은 자리로 다시 Apply를 부른다
//
// 게임 스레드 전용이다.
class ROCKS_TERRAINTOOLS_API TerrainSculptStroke final {
public:
    TerrainSculptStroke(TerrainSculptTool tool, const Guid& terrainGuid,
                        const Guid& layerGuid) noexcept;

    // Erosion이 칠 layer의 단단함을 물을 소스다. values.usesLayerHardness를 켜고 적용하기 전에
    // 준다. source는 이 객체보다 오래 산다.
    void SetHardnessSource(TerrainLayerHardnessSource* source) noexcept {
        hardness_ = source;
    }

    // positions에 한 번 적용한다. 세기에는 마지막 자리의 펜 압력을 곱한다. values와 brush는 부를
    // 때마다 달라도 된다. 원의 크기와 감쇠는 values의 것이다. seconds는 앞 적용에서 지난 시간이고
    // Sculpt만 쓴다. 결과는 달라진 정점의 사각형(max는 들지 않는다)이고, 달라진 것이 없으면 비어
    // 있으며 기록과 예약도 없다. 오류:
    // - 유한하지 않은 자리, 유효하지 않은 설정(TerrainSculptValues::IsValid)이나 붓
    //   (TerrainStrokeBrush::Evaluate), 단단함을 쓰는데 소스가 없음 InvalidArgument
    // - 소스가 단단함을 답하지 못하면 그 오류(Error 로그)
    // - World의 다른 편집이 진행 중이면 Busy
    // - 지형, 주인, layer가 없으면 NotFound
    // - 고칠 수 없는 layer PermissionDenied(까닭은 CheckTerrainToolLayer)
    // - 할당 실패 OutOfMemory
    // - 읽기, 기록, 예약의 오류(Error 로그)
    // 병합 예약이 실패한 때를 빼면 지형은 그대로다. 그때는 부르는 쪽이 기록을 되돌린다.
    Result<IntRect> Apply(World& world, const TerrainSculptValues& values,
                          const TerrainStrokeBrush& brush,
                          Span<const TerrainBrushPosition> positions, double seconds,
                          TerrainChangeSink& sink) noexcept;

private:
    Result<IntRect> ApplyBrush(World& world, const TerrainSculptValues& values,
                               const TerrainBrushSpace& space, const TerrainBrushValues& brush,
                               Span<const TerrainBrushPosition> positions, double seconds,
                               TerrainChangeSink& sink) noexcept;
    // 열 침식과 그 잡음이다.
    Result<void> Erode(const TerrainWorldEdit& edit, const TerrainSculptValues& values,
                       const TerrainBrushValues& brush, TerrainHeightGrid& grid) const noexcept;
    // 기준 높이를 정한다. 읽을 자리가 없으면 거짓이다.
    Result<bool> PrepareFlatten(const TerrainWorldEdit& edit, const TerrainSculptValues& values,
                                const TerrainBrushSpace& space, const Vec2d& position) noexcept;

    TerrainSculptTool tool_ = TerrainSculptTool::Sculpt;
    Guid terrainGuid_{};
    Guid layerGuid_{};
    TerrainLayerHardnessSource* hardness_ = nullptr;
    // Flatten이 처음 적용할 때 읽은 기준이다.
    Optional<TerrainFlattenTarget> flatten_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
