#pragma once

#include <AssetCooker/CookBulkSource.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <LevelAssets/StreamingActorDescriptor.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <World/Level.h>
#include <WorldStreamingEditor/StreamingPartition.h>

#include "LevelCookParts.h"
#include "LevelRecode.h"

// 스트리밍 레벨의 셀 쿠킹이다(Docs/Design/WorldStreaming 3장). 순서: SplitLevelForStreaming(다시
// 쓰기 콜백 — 스트리밍 행을 본문과 대조하고 셀을 나눠 셀마다의 Level을 만든다) →
// MakeStreamingCellRecords(본문을 bulk에 두고 셀 표를 만든다) → MoveComponentRowsToCells.
namespace rocks::level_detail {

// 레벨 하나의 셀 쿠킹 상태다(Cook 동안 산다).
struct LevelStreamingCookState {
    LevelStreamingCookState(Allocator& allocator, CookContext& cookContext) noexcept
        : context(&cookContext), descriptors(allocator), partition(allocator),
          actorCells(allocator), blockingGrids(allocator), clientOnlyGrids(allocator),
          packed(allocator) {
    }

    CookContext* context = nullptr;
    // LevelAsset::streaming과 streamingDescriptors의 사본이다(부르는 쪽이 채운다).
    bool enabled = false;
    Array<StreamingActorDescriptor> descriptors;
    // 나눈 결과다. 셀 번호는 partition.cells의 자리다.
    StreamingPartition partition;
    // 셀로 간 Actor의 entity와 셀 번호다.
    HashMap<Guid, uint32> actorCells;
    // 격자 번호마다의 blockOnSlowStreaming·clientOnlyVisible이다.
    Array<bool> blockingGrids;
    Array<bool> clientOnlyGrids;
    // 압축한 셀 본문이다(쿠킹 패키지를 다 쓸 때까지 bulk가 빌린다).
    Array<Array<uint8>> packed;
};

// LevelRecodeCells::split이다(user = LevelStreamingCookState*). level(Strip하고 배치를 고친 임시
// Registry의 Level)을 셀로 나눠 셀마다의 새 Level을 cells에 셀 번호 순으로 더한다. 스트리밍을 켜지
// 않은 레벨은 셀이 없다.
//
// 오류(진단은 context): 저장한 스트리밍 행이 본문과 다름 CorruptData(StreamingDescriptorsStale —
// 레벨을 다시 저장해야 한다), 묶음을 격자에 놓을 수 없음 InvalidArgument(StreamingCellTooLarge),
// 층 에셋 열기 오류, 객체 접근 오류, 할당 실패.
Result<void> SplitLevelForStreaming(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle level, Array<RootRef<Level>>& cells,
                                    void* user) noexcept;

// 인코딩한 셀 본문(parts — 셀 번호 순)을 bulk에 두고 셀 표를 out에 만든다. parts와 state는 쿠킹
// 패키지를 다 쓸 때까지 산다. 오류(진단은 context): 의존 분류·압축·bulk 오류, 할당 실패.
Result<void> MakeStreamingCellRecords(LevelStreamingCookState& state, Array<LevelRecodePart>& parts,
                                      LevelCookReferenceReader& reader, bool packBulk,
                                      CookChainedBulkSource& bulk,
                                      Array<StreamingCellRecord>& out) noexcept;

// rows(쿠킹한 componentData 행 — 키 순)에서 셀 Actor의 행을 그 셀로 옮긴다. 순서는 그대로다.
// 오류: 할당 실패(진단은 context).
Result<void> MoveComponentRowsToCells(LevelStreamingCookState& state,
                                      Array<LevelComponentData>& rows,
                                      Array<StreamingCellRecord>& cells) noexcept;

// 레벨 쿠킹 키에 월드 층 에셋을 쓴다: 저장한 의존 가운데 지금 색인에 있는 층의 수와, 층마다(의존
// 표 순) id와 패키지 지문이다. 셀 나누기가 층의 종류를 읽으므로 층을 고치거나 지우면 레벨을 다시
// 쿠킹한다. 오류: 색인 조회 오류, 할당 실패.
Result<void> WriteStreamingLayerKey(Allocator& allocator, NuggetKeyWriter& writer,
                                    const AssetIndexEntry& entry, const AssetIndex& index) noexcept;

} // namespace rocks::level_detail
