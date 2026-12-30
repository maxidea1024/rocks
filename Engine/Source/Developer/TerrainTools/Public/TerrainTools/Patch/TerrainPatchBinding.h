#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Patch/TerrainPatchProblem.h>

namespace rocks {

class TerrainChangeSink;
class World;
struct TerrainPatchLayerEntry;
struct TerrainSettings;

// 지형 패치(TerrainPatchComponent)를 지형의 패치 layer에 붙이고
// 검사한다(Docs/Design/Terrain 15.8절). 에디터는 새 패치를 스스로 붙이므로(TerrainPatchPlacement),
// 이것은 붙지 않은 패치를 고치거나 명령줄에서 만든 패치를 붙일 때 쓴다. World의 게임 스레드에서
// 부르고, 부르는 동안 패치나 지형을 빌리고 있지 않아야 한다.
//
// 사용 예:
//   auto problem = TerrainPatchBinding::Check(world, patch);
//   if (problem && problem.Value() != TerrainPatchProblem::None) {
//       TerrainDiscardChangeSink sink;   // 에디터는 Transaction에 기록하는 sink를 준다
//       if (auto bound = TerrainPatchBinding::Bind(world, patch, settings, sink); !bound) { ... }
//   }
class ROCKS_TERRAINTOOLS_API TerrainPatchBinding {
public:
    TerrainPatchBinding() = delete;

    // patch가 지형에 제대로 붙었는지 본다. World를 바꾸지 않는다. 오류: patch가 World의 패치가
    // 아니면 그 읽기 오류, 할당 실패.
    static Result<TerrainPatchProblem> Check(World& world, ObjectHandle patch) noexcept;

    // patch가 가리키는 지형의 주인 Actor다. 가리키지 않거나, 로드되지 않았거나, World에 등록된
    // 지형이 아니면 null이다. 오류는 Check와 같다.
    //
    // 사용 예(패치의 지형에 있는 패치 layer):
    //   auto terrain = TerrainPatchBinding::FindTerrain(world, patch);
    //   if (terrain && !terrain.Value().IsNull()) {
    //       (void)TerrainPatchBinding::ListLayers(world, terrain.Value(), layers);
    //   }
    static Result<ObjectHandle> FindTerrain(World& world, ObjectHandle patch) noexcept;

    // 지형의 주인 terrain의 패치 layer를 지형의 차례로 out 뒤에 더한다. 오류: terrain이 Terrain
    // Actor가 아니면 그 읽기 오류, 할당 실패(out은 앞의 것까지 담는다).
    static Result<void> ListLayers(World& world, ObjectHandle terrain,
                                   Array<TerrainPatchLayerEntry>& out) noexcept;

    // patch를 다음 차례로 붙인다. 먼저 되는 것을 쓴다.
    // 1. 이미 가리키는 edit layer가 있는 지형. 그것이 패치 layer면 그대로 붙인다.
    // 2. 이미 가리키는 지형
    // 3. 패치의 원점 아래에 component가 있는 지형, 없으면 지형 색인의 첫 지형
    // 지형만 정해졌으면 그 지형의 첫 패치 layer에 붙이고, 없으면 "Patches" layer를 맨 위에 만들어
    // sink에 기록한다. 만들 때는 settings의 layer 수 상한을 따른다. 이미 바르게 붙었으면 아무것도
    // 쓰지 않는다. 필드 쓰기는 EditObjects(출처 Tool)라 열린 Transaction이 기록한다.
    //
    // 오류:
    // - 붙일 지형이 없으면 NotFound, layer 수가 상한이면 CapacityExceeded다. 아무것도 바꾸지 않고
    //   로그도 남기지 않는다(까닭은 부르는 쪽이 알린다).
    // - patch가 World의 패치가 아니면 그 읽기 오류다.
    // - layer 만들기와 필드 쓰기의 실패는 원인 Error와 그 오류다. 쓰기가 실패하면 만든 layer가 남을
    //   수 있어, Transaction을 연 쪽이 취소한다.
    static Result<void> Bind(World& world, ObjectHandle patch, const TerrainSettings& settings,
                             TerrainChangeSink& sink) noexcept;

    // 지형을 새로 만들어 바꿀 때(크기 바꾸기) oldTerrain에 붙은 패치를 모두 newTerrain으로 옮긴다.
    // oldLayers[i]에 붙은 패치는 newLayers[i]에 붙는다. 두 목록의 길이는 같다. 둘 다 World에 있는
    // 동안 부른다. 패치의 자리와 값은 그대로다.
    //
    // 오류: 길이가 다르면 InvalidArgument, 패치를 읽거나 쓰지 못하면 원인 Error와 그 오류다. 앞에
    // 옮긴 패치는 되돌리지 않는다.
    static Result<void> Rebind(World& world, ObjectHandle oldTerrain, Span<const Guid> oldLayers,
                               ObjectHandle newTerrain, Span<const Guid> newLayers) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
