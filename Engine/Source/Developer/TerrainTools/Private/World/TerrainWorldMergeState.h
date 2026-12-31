#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/EditObjects.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyPath.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TerrainTools/World/TerrainGroupNeighbors.h>
#include <TerrainTools/World/TerrainMergeOutcome.h>

namespace rocks {

class TerrainBrushStageSet;
class TerrainCollisionSource;
class TerrainHeightChanges;
class TerrainInfo;
class TerrainPaintLayerSource;
class TerrainPatchSet;
class TerrainWorldEdit;
class TerrainWorldSubsystem;
class World;
struct TerrainMergedWeights;

// World 병합 처리 한 번에서 component 하나의 진행이다(Docs/Design/Terrain 2.7절 TN2d1 세부).
// heightsFailed·weightsFailed는 병합 뒤 단계(법선·bounds·배치·알림)가 실패해 그 종류의 예약을
// 되돌려야 한다는 마커다. allocationsWritten은 배치 필드를 바꿨다는 마커다(weight를 섞지 않은 같은
// 묶음 component도 바뀔 수 있다 — Weightmap 알림).
struct TerrainWorldMergeEntry {
    TerrainMergeKind requested = TerrainMergeKind::None;
    bool heightsMerged = false;
    bool heightsFailed = false;
    // 법선 값이 하나라도 바뀌었다(이웃을 병합하며 쓴 경계 한 줄 포함).
    bool normalsWritten = false;
    bool weightsMerged = false;
    bool weightsFailed = false;
    bool layerSetChanged = false;
    bool allocationsWritten = false;
    // 미룸 처리(deferFieldWrites)에서 bounds 값이 바뀌어 쓰지 않았다(Heightmap 예약을 되돌린다).
    bool heightsDeferred = false;
    // 미룸 처리에서 칠 layer 집합이 배치와 달라 weight를 넣지 않았다(Weightmap 예약을 되돌린다).
    bool weightsDeferred = false;
    // 패치의 텍스처를 읽지 못해 병합하지 않았다(그 종류의 예약을 되돌린다 — 오류가 아니다, 15.7절).
    bool isBlocked = false;
    // 충돌을 다시 만들어야 하는데 만들지 못했다(실패·미룸 — Collision 예약을 되돌린다).
    bool collisionAgain = false;
};

// World 병합 처리 한 번의 상태다(TerrainWorldMerge::Process가 만들고 단계 함수가 고친다).
// entries는 편집 묶음 component 순서이고 indices는 handle → 그 번호다.
struct TerrainWorldMergeState {
    // 첫 오류를 둔다(component마다 독립이라 나머지를 이어 처리한다).
    void Fail(ErrorCode error) noexcept {
        if (firstError == ErrorCode::None) {
            firstError = error;
        }
    }

    // handle의 묶음 번호다. 없으면 entries.Size()다.
    usize IndexOf(ObjectHandle component) const noexcept {
        const usize* found = indices.Find(component);
        return found != nullptr ? *found : entries.Size();
    }

    World& world;
    TerrainWorldSubsystem& subsystem;
    const TerrainInfo& info;
    TerrainWorldEdit& edit;
    const ObjectAccessContext& access;
    const TerrainComponentTexels& texels;
    // 가장자리를 맞대는 같은 LOD 그룹의 지형들이다(9.3.1절).
    const TerrainGroupNeighbors& group;
    // 이 지형의 패치다. 보이는 패치 layer가 없으면 null이다(15.6절).
    const TerrainPatchSet* patches = nullptr;
    // 결과에 적을 패치다. 숨긴 layer의 것도 든다. 패치 layer도, 적힌 패치도 없으면 null이다
    // (15.7절).
    const TerrainPatchSet* appliedPatches = nullptr;
    // 이 지형의 스크립트 brush의 단이다(18.5절). null이 아니다.
    const TerrainBrushStageSet* brushStages = nullptr;
    Array<TerrainWorldMergeEntry> entries{TerrainAllocator()};
    HashMap<ObjectHandle, usize> indices{TerrainAllocator()};
    ErrorCode firstError = ErrorCode::None;
    TerrainMergeOutcome outcome;
    // EditObjects 필드 쓰기를 미루는지다(TerrainWorldMergeOptions::deferFieldWrites).
    bool deferFieldWrites = false;
    // 병합을 예약한 다른 지형을 모으는 곳이다(TerrainWorldMergeOptions::groupTerrains).
    Array<Guid>* groupTerrains = nullptr;
    // 패치가 빠진 레벨을 모으는 곳이다(TerrainWorldMergeOptions::missingPatchLevels).
    Array<AssetId>* missingPatchLevels = nullptr;
    // 바뀐 바닥을 모으는 곳이다(TerrainWorldMergeOptions::heightChanges).
    TerrainHeightChanges* heightChanges = nullptr;
};

// 칸 키의 묶음 번호다(칸이 비었으면 entries.Size()).
usize TerrainWorldMergeIndexAt(const TerrainWorldMergeState& state, IntVec2 key) noexcept;

// TerrainComponent 필드 경로들을 해석해 paths·items(Committed)에 담는다(먼저 비운다). 실패는
// Error 로그와 그 오류다.
Result<void> TerrainWorldMergeFieldItems(World& world, Span<const StringView> names,
                                         Array<PropertyPathBuffer>& paths,
                                         Array<EditItem>& items) noexcept;

// index번 component를 stage 단계에서 병합하지 못했다는 Error 로그를 남긴다(지형 GUID·component
// 이름·칸 키·오류).
void TerrainWorldMergeLogFailure(const TerrainWorldMergeState& state, usize index, StringView stage,
                                 ErrorCode error) noexcept;

// index번 component의 병합 높이나 구멍이 바뀐 곳을 state.heightChanges에 적는다(6.7절). 병합 결과를
// 바꾸기 직전에 부른다. 적지 못하면 Error 로그다: 병합은 그대로 이어 간다.
void TerrainWorldMergeNoteHeights(TerrainWorldMergeState& state, usize index,
                                  Span<const uint16> before, Span<const uint16> after) noexcept;
void TerrainWorldMergeNoteHoles(TerrainWorldMergeState& state, usize index,
                                Span<const TerrainMergedWeights> before,
                                Span<const TerrainMergedWeights> after) noexcept;

// 단계 함수다(차례로 부른다). 실패는 entry 마커·Fail·Error 로그로 남기고 돌려주지 않는다.
void TerrainWorldMergeHeights(TerrainWorldMergeState& state) noexcept;
void TerrainWorldMergeNormals(TerrainWorldMergeState& state) noexcept;
// 높이를 병합한 component가 저장하는 이웃 줄을 다시 적는다(법선을 모두 구한 뒤에 부른다).
void TerrainWorldMergeGroupRows(TerrainWorldMergeState& state) noexcept;
void TerrainWorldMergeBounds(TerrainWorldMergeState& state) noexcept;
void TerrainWorldMergeWeights(TerrainWorldMergeState& state,
                              TerrainPaintLayerSource& paintLayers) noexcept;
void TerrainWorldMergeAllocations(TerrainWorldMergeState& state,
                                  TerrainPaintLayerSource& paintLayers) noexcept;
void TerrainWorldMergeCollision(TerrainWorldMergeState& state,
                                TerrainCollisionSource& collision) noexcept;
// 예약된 component에 닿는 패치의 텍스처를 푼다(높이와 weight를 병합하기 전에 부른다). 실패는 할당
// 오류다. 텍스처를 읽지 못한 패치에 닿는 component는 병합하지 않는다(isBlocked).
Result<void> TerrainWorldLoadPatchImages(TerrainWorldMergeState& state) noexcept;
// 병합한 component에 적용한 패치를 적는다(모든 단계 뒤에 부른다).
void TerrainWorldMergeStorePatches(TerrainWorldMergeState& state) noexcept;
// 새 높이와 다른 줄을 저장한 그룹 이웃의 병합을 예약한다.
void TerrainWorldMergeGroupRequests(TerrainWorldMergeState& state) noexcept;

// key 칸 component의 법선 격자(origin부터 side × side)에서 자기 지형에 없는 정점(valid가 0)을 그룹
// 이웃의 높이로 채운다. 이웃이 없는 방향은 저장된 줄을 쓴다(9.3.1절).
void TerrainWorldMergeFillGroup(TerrainWorldMergeState& state, IntVec2 key, IntVec2 origin,
                                int32 side, Span<uint16> heights, Span<uint8> valid) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
