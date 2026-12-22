#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/EditObjects.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyPath.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TerrainTools/World/TerrainMergeOutcome.h>

namespace rocks {

class TerrainCollisionSource;
class TerrainInfo;
class TerrainPaintLayerSource;
class TerrainWorldEdit;
class TerrainWorldSubsystem;
class World;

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
    Array<TerrainWorldMergeEntry> entries{TerrainAllocator()};
    HashMap<ObjectHandle, usize> indices{TerrainAllocator()};
    ErrorCode firstError = ErrorCode::None;
    TerrainMergeOutcome outcome;
    // EditObjects 필드 쓰기를 미루는지다(TerrainWorldMergeOptions::deferFieldWrites).
    bool deferFieldWrites = false;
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

// 단계 함수다(차례로 부른다). 실패는 entry 마커·Fail·Error 로그로 남기고 돌려주지 않는다.
void TerrainWorldMergeHeights(TerrainWorldMergeState& state) noexcept;
void TerrainWorldMergeNormals(TerrainWorldMergeState& state) noexcept;
void TerrainWorldMergeBounds(TerrainWorldMergeState& state) noexcept;
void TerrainWorldMergeWeights(TerrainWorldMergeState& state,
                              TerrainPaintLayerSource& paintLayers) noexcept;
void TerrainWorldMergeAllocations(TerrainWorldMergeState& state,
                                  TerrainPaintLayerSource& paintLayers) noexcept;
void TerrainWorldMergeCollision(TerrainWorldMergeState& state,
                                TerrainCollisionSource& collision) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
