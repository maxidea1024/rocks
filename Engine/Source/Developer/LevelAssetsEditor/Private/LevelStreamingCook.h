#pragma once

#include <AssetCooker/CookBulkSource.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <LevelAssets/WorldLayerType.h>

#include "LevelCookParts.h"
#include "LevelRecode.h"
#include "LevelStreamingSplit.h"

// 스트리밍 레벨의 셀 쿠킹이다(Docs/Design/WorldStreaming 3장). 순서: SplitLevelForStreaming(다시
// 쓰기 콜백 — 스트리밍 행을 본문과 대조하고 셀을 나눠 셀마다의 Level을 만든다) →
// MakeStreamingCellRecords(본문을 bulk에 두고 셀 표를 만든다) → MoveComponentRowsToCells.
namespace rocks::level_detail {

// 쿠킹 문맥에서 층 에셋을 열고 진단을 둔다.
class LevelStreamingCookHost final : public LevelStreamingSplitHost {
public:
    explicit LevelStreamingCookHost(CookContext& context) noexcept : context_(context) {
    }

    Result<WorldLayerType> ReadLayerType(AssetId layer) noexcept override;
    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, AssetId related) noexcept override;
    Result<void> Warn(AssetDiagnosticCode code, AssetId related) noexcept override;

private:
    Result<WorldLayerType> FailLayer(AssetDiagnosticCode code, ErrorCode error,
                                     AssetId layer) noexcept;

    CookContext& context_;
};

// 레벨 하나의 셀 쿠킹 상태다(Cook 동안 산다).
struct LevelStreamingCookState final : LevelStreamingSplitState {
    LevelStreamingCookState(Allocator& allocator, CookContext& cookContext) noexcept
        : LevelStreamingSplitState(allocator), context(&cookContext), cookHost(cookContext),
          packed(allocator) {
        level = cookContext.entry->id;
        hooks = cookContext.hooks;
        host = &cookHost;
    }

    CookContext* context = nullptr;
    LevelStreamingCookHost cookHost;
    // 압축한 셀 본문이다(쿠킹 패키지를 다 쓸 때까지 bulk가 빌린다).
    Array<Array<uint8>> packed;
    // 셀 본문의 Sparks 클래스가 쓰는 에셋의 공급이다(없으면 null).
    const LevelScriptClassKeySource* scripts = nullptr;
};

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
