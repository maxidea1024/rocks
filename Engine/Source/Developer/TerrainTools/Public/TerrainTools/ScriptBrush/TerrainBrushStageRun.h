#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Brushes/TerrainBrushArea.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/ScriptBrush/TerrainBrushRunTarget.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStagePaintResult.h>

namespace rocks {

class TerrainPaintLayerSource;
class TerrainWorldEdit;
class World;
struct TerrainBrushStage;
struct TerrainBrushStageState;

// 단 하나를 한 번 돌리는 데 드는 값이다(Docs/Design/Terrain 18.6절): 지형 전체의 입력을 만들고,
// brush가 그린 결과를 받아 component마다의 행에 넣는다. 그리는 일은 하지 않는다. 만든 뒤 Store까지
// World를 보지 않으므로 그 사이에 지형이 바뀌어도 된다.
//
// 그림의 texel은 지형의 정점이고(TerrainBrushArea) 행 사이에 빈 곳이 없다. 높이는 지형 원점에서 잰
// 높이(cm)의 32 bit float, weight와 구멍은 0–255인 1 byte다. component가 없는 정점은 높이 0 cm,
// weight 0이고 그 자리의 결과는 버린다.
//
// 사용 예:
//   auto run = TerrainBrushStageRun::Make(world, guid, stage, kinds, paintLayers);
//   for (usize index = 0; index < run.Value().Targets().Size(); ++index) {
//       run.Value().FillInput(index, pixels);      // 올리고, 그리고, 읽는다
//       auto taken = run.Value().TakeOutput(index, result);
//   }
//   auto stored = run.Value().Store(world, state);
class ROCKS_TERRAINTOOLS_API TerrainBrushStageRun {
public:
    TerrainBrushStageRun() noexcept = default;
    TerrainBrushStageRun(TerrainBrushStageRun&&) noexcept = default;
    TerrainBrushStageRun& operator=(TerrainBrushStageRun&&) noexcept = default;
    TerrainBrushStageRun(const TerrainBrushStageRun&) = delete;
    TerrainBrushStageRun& operator=(const TerrainBrushStageRun&) = delete;

    // stage의 kinds(Heightmap, Weightmap) 가운데 단이 바꾸는 것의 입력을 만든다. 게임 스레드에서,
    // 지형을 빌리지 않은 채 부른다. 오류: 지형이 없거나 component가 없거나 layer가 없으면 NotFound,
    // Z scale이 0이면 InvalidArgument, 바꿀 것이 없으면 InvalidArgument, 아래 layer의 패치가 읽는
    // 텍스처가 아직 없으면 NotReady 같은 그 오류, 칠 layer의 섞기 값이 없는 오류, 할당 실패.
    static Result<TerrainBrushStageRun> Make(World& world, const Guid& terrainGuid,
                                             const TerrainBrushStage& stage, TerrainMergeKind kinds,
                                             TerrainPaintLayerSource& paintLayers) noexcept;

    const Guid& TerrainGuid() const noexcept {
        return terrainGuid_;
    }

    const Guid& Layer() const noexcept {
        return layer_;
    }

    // 넣을 종류다.
    TerrainMergeKind Kinds() const noexcept {
        return kinds_;
    }

    const TerrainBrushArea& Area() const noexcept {
        return area_;
    }

    // 높이가 먼저다. 한 번 이상 있다.
    Span<const TerrainBrushRunTarget> Targets() const noexcept {
        return targets_.View();
    }

    // target의 texel 하나의 byte다.
    usize TexelBytes(usize target) const noexcept;
    // target의 그림의 byte다.
    usize ImageBytes(usize target) const noexcept;

    // target의 입력을 pixels에 쓴다. 크기가 ImageBytes와 다르면 InvalidArgument다.
    Result<void> FillInput(usize target, Span<uint8> pixels) const noexcept;

    // target의 결과를 받는다. 범위를 벗어난 높이는 가장 가까운 값이 된다. 오류: 크기가 다르면
    // InvalidArgument, component가 있는 정점에 수가 아니거나 무한한 높이가 있으면 CorruptData. 할당
    // 실패. 실패하면 앞서 받은 것이 남는다.
    Result<void> TakeOutput(usize target, Span<const uint8> pixels) noexcept;

    // 받은 결과를 component의 행에 넣고, 병합이 쓰는 값이 달라진 component의 병합을 예약하고, 행이
    // 달라진 proxy를 저장할 것으로 둔다. 그 사이에 없어진 component는 건너뛴다. 편집 기록에 남지
    // 않는다. 병합을 예약한 component의 수를 돌려준다. 한 번만 부른다.
    //
    // 오류: 결과를 다 받지 않았으면 InvalidArgument, 지형이 없으면 NotFound, 적거나 예약하지 못한
    // 오류(앞의 component는 이미 적혔다).
    Result<usize> Store(World& world, const TerrainBrushStageState& state) noexcept;

private:
    struct Component {
        ObjectHandle object;
        // 영역의 왼쪽 위에서 잰 첫 정점이다.
        IntVec2 first;
        Array<uint16> inputHeights{TerrainAllocator()};
        Array<uint16> heights{TerrainAllocator()};
        // 높이가 아닌 대상의 순서다.
        Array<TerrainBrushStagePaintResult> weights{TerrainAllocator()};
    };

    Result<void> ReadPlace(World& world) noexcept;
    Result<void> AddTargets(World& world, const TerrainBrushStage& stage) noexcept;
    Result<void> ReadInputs(const TerrainWorldEdit& edit, World& world,
                            TerrainPaintLayerSource& paintLayers) noexcept;
    // component의 행 row의 첫 정점이 그림에서 몇째 texel인지다.
    usize RowStart(const Component& component, usize row) const noexcept;
    // 높이가 아닌 대상 가운데 몇째인지다.
    usize PaintIndex(usize target) const noexcept;

    Guid terrainGuid_;
    Guid layer_;
    TerrainMergeKind kinds_ = TerrainMergeKind::None;
    TerrainBrushArea area_;
    // 정점 하나의 높이 값 1이 몇 cm인지다.
    double heightUnit_ = 0.0;
    // component 한 변의 정점 수다.
    usize side_ = 0;
    // 영역의 왼쪽 위 정점이다.
    IntVec2 origin_;
    Array<TerrainBrushRunTarget> targets_{TerrainAllocator()};
    Array<Component> components_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
