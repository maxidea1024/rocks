#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/Edit/TerrainCombinedEnd.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageSet.h>
#include <TerrainTools/World/TerrainWorldEditLayer.h>

namespace rocks {

class TerrainChangeSink;
class World;

// World에 놓인 지형 하나의 편집 묶음이다(Docs/Design/Terrain 2.7절 TN2d1 세부 — UE
// FLandscapeEditDataInterface(ULandscapeInfo*)). 지형 색인(TerrainInfo)의 component 편집 소스와
// 주인 Terrain의 edit layer로 TN1e TerrainEditData를 채워, 도구·병합 처리가 정점 사각형으로 읽고
// 쓰게 한다.
//
// 사용 예(높이 칠하기 한 번):
//   TerrainDiscardChangeSink sink;
//   auto edit = TerrainWorldEdit::Open(world, terrainGuid, sink);
//   if (!edit) { return edit.Error(); }
//   auto written = edit.Value().Data().WriteHeights(layerGuid, rect, values.View());
//   // 조작이 끝나면 edit를 놓는다(World Tick 전에).
//
// 수명: World 게임 스레드 전용이다. component Borrow를 쥐므로 조작 하나 동안만 두고 World Tick·
// Shutdown 전에 놓는다. 사는 동안 그 지형의 component 추가·삭제·SetEditData·ResetEditData, edit
// layer 목록·속성 변경을 하지 않는다(빌린 포인터·layer 상태가 낡는다 — TN1e 수명 규칙). sink는
// 묶음보다 오래 살아야 한다(Data()의 쓰기가 기록한다). 이동만 된다.
class ROCKS_TERRAINTOOLS_API TerrainWorldEdit {
public:
    TerrainWorldEdit(TerrainWorldEdit&&) noexcept = default;
    TerrainWorldEdit& operator=(TerrainWorldEdit&&) noexcept = default;
    TerrainWorldEdit(const TerrainWorldEdit&) = delete;
    TerrainWorldEdit& operator=(const TerrainWorldEdit&) = delete;

    // 지형(terrainGuid)의 편집 묶음을 연다. 먼저 World API 밖에서 사라진 항목을 정리하고
    // (TerrainWorldSubsystem::PruneGone), component를 칸 키 행 우선 순서로 빌린다.
    // edit layer는 주인 editLayers 순서(아래가 0번)다.
    // 실패:
    // - World에 지형 색인(TerrainWorldSubsystem)이 없거나 지형이 색인에 없으면 NotFound다.
    // - 주인(Terrain)이 없으면 NotFound와 Warning이다(edit layer 목록은 주인에 있다).
    // - edit layer: null 항목·guid null·null 빼기 항목은 InvalidArgument, 빌리기 실패는 그 오류다.
    //   모두 Error 로그(지형 GUID·layer 번호)를 남긴다.
    // - component: 빌리기 실패는 그 오류, 편집 소스가 없으면 InvalidArgument다. 모두 Error
    //   로그(component 이름·칸 키)를 남긴다.
    // - TerrainEditData::Create의 오류(layer 데이터가 없는 component 등)는 그대로 돌려준다.
    // - 할당 실패는 OutOfMemory다.
    static Result<TerrainWorldEdit> Open(World& world, const Guid& terrainGuid,
                                         TerrainChangeSink& sink) noexcept;

    // vertices에 걸친 component만 빌린다. 그 안에 빈 칸이 있으면 그 칸을 둘러싼 이웃도 빌린다(빈
    // 칸의 높이를 이웃에서 이어 받는다). 걸친 component가 없으면 빈 묶음이다. 도구처럼 작은 곳을
    // 자주 고치는 쪽이 쓴다. 오류는 위 Open과 같고, 뒤집힌 사각형은 InvalidArgument다.
    //
    // 사용 예:
    //   auto edit = TerrainWorldEdit::Open(world, guid, {IntVec2(10, 10), IntVec2(40, 40)}, sink);
    static Result<TerrainWorldEdit> Open(World& world, const Guid& terrainGuid,
                                         const TerrainVertexRect& vertices,
                                         TerrainChangeSink& sink) noexcept;

    // 사각형의 정점을 가진 칸들의 첫 칸과 마지막 칸이다. 칸 경계의 정점은 양쪽 칸이 모두 갖는다.
    static IntVec2 FirstKey(const TerrainVertexRect& vertices, int32 componentSizeQuads) noexcept;
    static IntVec2 LastKey(const TerrainVertexRect& vertices, int32 componentSizeQuads) noexcept;

    int32 ComponentSizeQuads() const noexcept {
        return componentSizeQuads_;
    }

    // 칸 key의 component를 빌렸는지다.
    bool HasComponent(IntVec2 key) const noexcept;

    // 정점 사각형 읽기·쓰기 묶음이다(component 입력 번호는 ComponentAt과 같다).
    TerrainEditData& Data() noexcept {
        return data_;
    }

    const TerrainEditData& Data() const noexcept {
        return data_;
    }

    usize ComponentCount() const noexcept {
        return components_.Size();
    }

    // index번 component handle이다(칸 키 행 우선 순서). index는 ComponentCount() 안이어야 한다.
    ObjectHandle ComponentAt(usize index) const noexcept {
        return components_[index];
    }

    // index번 component의 칸 키다(sectionBase = 칸 키 × componentSizeQuads).
    IntVec2 ComponentKey(usize index) const noexcept {
        return keys_[index];
    }

    // index번 component의 빌린 편집 소스이다(묶음이 사는 동안 유효하다).
    TerrainComponentEditData& EditData(usize index) noexcept {
        return *editData_[index];
    }

    const TerrainComponentEditData& EditData(usize index) const noexcept {
        return *editData_[index];
    }

    usize LayerCount() const noexcept {
        return layers_.Size();
    }

    // index번 edit layer다(아래가 0번). index는 LayerCount() 안이어야 한다.
    const TerrainWorldEditLayer& LayerAt(usize index) const noexcept {
        return layers_[index];
    }

    // 아래에서 layerCount개까지의 layer에 보이는 패치 layer가 있으면 지형의 패치를, 없으면 null을
    // 준다. 처음 필요할 때 World에서 한 번 모아 묶음이 사는 동안 쓴다(Docs/Design/Terrain 15.5절).
    // 포인터는 묶음을 옮기거나 놓을 때까지 유효하다. 실패는 TerrainPatchSet::Collect와 같다.
    Result<const TerrainPatchSet*> PatchesBelow(usize layerCount) const noexcept;

    // 아래에서 layerCount개까지의 layer 가운데 보이고 alpha가 0이 아닌 패치 layer에 붙고
    // components의 칸에 닿는 패치가 kind(Heightmap이나 Weightmap 하나)에 쓰는 텍스처를 푼다
    // (TerrainPatchSet::LoadImages). PatchesBelow가 준 값을 읽기 전에 부른다.
    // 읽지 못한 텍스처는 여기서 실패하지 않는다: 그 패치를 읽을 때 실패한다. 실패는 PatchesBelow의
    // 오류와 할당 오류다.
    Result<void> LoadPatchImages(usize layerCount, Span<const IntVec2> components,
                                 TerrainMergeKind kind) const noexcept;

    // 병합 결과에 적을 패치다(15.7절). 지형에 패치 layer가 있거나(보이지 않아도) 빌린 component에
    // 적힌 패치가 있으면 지형의 패치를, 아니면 null을 준다. 나머지는 PatchesBelow와 같다.
    Result<const TerrainPatchSet*> AppliedPatches() const noexcept;

    // 지형의 스크립트 brush의 단이다(18.5절). 처음 필요할 때 World에서 한 번 모아 묶음이 사는 동안
    // 쓴다. 성공하면 null이 아니다. 포인터는 묶음을 옮기거나 놓을 때까지 유효하다. 실패는
    // TerrainBrushStageSet::Collect와 같다.
    Result<const TerrainBrushStageSet*> BrushStages() const noexcept;

    // 0번 layer부터 layerGuid layer까지를 병합한 높이를 읽는다. 패치 layer의 패치와 스크립트
    // brush의 결과까지 넣는다. layerGuid layer의 brush까지 넣는지는 end가 정한다. 도구는 Data()의
    // 것 대신 이것을 쓴다. 실패는 TerrainEditData::ReadCombinedHeights, PatchesBelow, BrushStages와
    // 같다.
    Result<TerrainEditAccess>
    ReadCombinedHeights(const Guid& layerGuid, const TerrainVertexRect& rect, Span<uint16> out,
                        TerrainCombinedEnd end = TerrainCombinedEnd::LayerData) const noexcept;

    // 지형 정점 공간 → world 변환이다(TerrainWorldSubsystem::TerrainToWorld — 법선 scale). 열 때
    // 구하지 못했으면 NotFound다(주인이 있으므로 생기지 않는다).
    Result<Transform> Frame() const noexcept;

private:
    explicit TerrainWorldEdit(TerrainEditData&& data) noexcept;

    // vertices가 null이면 모든 component를 빌린다.
    static Result<TerrainWorldEdit> OpenPart(World& world, const Guid& terrainGuid,
                                             const TerrainVertexRect* vertices,
                                             TerrainChangeSink& sink) noexcept;

    // 지형의 패치를 처음이면 모아서 준다.
    Result<const TerrainPatchSet*> CollectPatches() const noexcept;

    TerrainEditData data_;
    Array<ObjectHandle> components_{TerrainAllocator()};
    Array<IntVec2> keys_{TerrainAllocator()};
    Array<Borrow<TerrainComponent>> borrows_{TerrainAllocator()};
    Array<TerrainComponentEditData*> editData_{TerrainAllocator()};
    Array<TerrainWorldEditLayer> layers_{TerrainAllocator()};
    Optional<Transform> frame_;
    // 패치를 처음 필요할 때 모은다.
    World* world_ = nullptr;
    Guid terrainGuid_;
    mutable Optional<TerrainPatchSet> patches_;
    mutable Optional<TerrainBrushStageSet> stages_;
    int32 componentSizeQuads_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
