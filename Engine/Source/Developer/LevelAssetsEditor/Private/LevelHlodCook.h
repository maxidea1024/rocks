#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <LevelAssets/HlodActorRecord.h>
#include <LevelAssets/HlodCellRecord.h>
#include <LevelAssets/HlodGridRecord.h>
#include <Object/AssetId.h>

#include "LevelEmbedCook.h"
#include "LevelRecode.h"
#include "LevelStreamingCook.h"

// 스트리밍 레벨의 쿠킹이 구운 HLOD를 셀로 나눠 보통 셀 뒤에 잇는다(Docs/Design/Hlod 5.1절). HLOD
// 레벨은 바깥 레벨에 합치지 않고 따로 나누므로 주 본문과 보통 셀은 HLOD가 있든 없든 같다. 순서:
// ReadLevelHlod(본문을 다시 쓰기 전) → SplitLevelWithHlod(다시 쓰기 콜백) →
// CheckHlodParts(인코딩한 뒤).
namespace rocks::level_detail {

// 읽은 HLOD를 셀로 나누는 입력이다. 쿠킹(LevelHlodCookState)과 Tryout(TryoutHlodSplit)이 채운다.
struct LevelHlodSplitState {
    LevelHlodSplitState(CookContext& outerContext,
                        LevelStreamingSplitState& streamingState) noexcept
        : context(&outerContext), streaming(&streamingState) {
    }

    // 바깥 레벨의 문맥과 셀이다. HLOD 셀이 streaming의 표 뒤에 이어진다.
    CookContext* context = nullptr;
    LevelStreamingSplitState* streaming = nullptr;
    // HLOD 레벨의 문맥과 편집 구성 본문이다. 나눌 본문이 없으면 levelContext가 null이다.
    CookContext* levelContext = nullptr;
    Span<const uint8> body;
    WorldBodyTables tables;
    // HLOD 레벨의 componentData 행과, 그 행을 받을 바깥 레벨의 표다. 옮기지 않으면 null이다.
    LevelComponentCookState* levelRows = nullptr;
    LevelComponentCookState* outerRows = nullptr;
    // 참이면 낡은 굽기 결과가 오류다(CookSettings::failOnStaleHlod).
    bool failOnStale = false;
    // 거짓이면 굽지 않았거나 낡은 결과를 알리지 않는다(같은 레벨을 다시 나눌 때).
    bool reports = true;
    // 그리는 대상이라 굽기 결과를 찾아 보았는지와, 확정한 결과를 읽었는지다.
    bool looked = false;
    bool baked = false;
    // 굽기 결과다(LevelHlodData의 같은 이름 칸). actors는 CopyHlodActorRecord가 옮긴 칸만 든다.
    AssetId data;
    Span<const HlodGridRecord> grids;
    Span<const HlodCellRecord> cells;
    Span<const HlodActorRecord> actors;
    // 나누기가 적는다. 보통 셀을 모두 나누고 HLOD를 나누기 시작했으면 참이다.
    bool reached = false;
};

// 레벨 하나의 HLOD 쿠킹 상태다. 쿠킹 패키지를 다 쓸 때까지 산다.
struct LevelHlodCookState final : LevelHlodSplitState {
    LevelHlodCookState(Allocator& allocator, LevelEmbedCookState& embeddingState) noexcept
        : LevelHlodSplitState(*embeddingState.context, *embeddingState.streaming),
          embedding(&embeddingState), gridRows(allocator), cellRows(allocator),
          actorRows(allocator) {
    }

    // HLOD 레벨은 embedding->sources의 하나가 된다. 저장한 의존과 선언한 파생 에셋을 안쪽 레벨과
    // 같은 길로 다루기 위해서다.
    LevelEmbedCookState* embedding = nullptr;
    // 읽은 HLOD 레벨이다. 셀로 나눌 HLOD가 없으면 null이다.
    LevelEmbedSource* source = nullptr;
    // grids, cells, actors가 가리키는 사본이다.
    Array<HlodGridRecord> gridRows;
    Array<HlodCellRecord> cellRows;
    Array<HlodActorRecord> actorRows;
};

// 기록을 옮긴다. actor는 나누기와 낡음 검사가 보는 칸만 옮긴다. 오류: 할당 실패.
Result<void> CopyHlodActorRecord(const HlodActorRecord& from, Array<HlodActorRecord>& out) noexcept;
Result<void> CopyHlodCellRecord(const HlodCellRecord& from, Array<HlodCellRecord>& out) noexcept;

// profile이 HLOD를 싣는지다. 그리지 않는 대상(전용 서버)은 싣지 않는다.
bool ProfileCooksHlod(const TargetProfile* profile) noexcept;

// 레벨의 굽기 결과 data(LevelAsset::hlodData)와 HLOD 레벨을 읽는다. 서버 프로필, 빈 data, 확정한 적
// 없는 자료는 아무 일도 하지 않는다. 다른 레벨의 자료를 가리키면 낡은 결과로 다루고
// (LevelHlodStale.h), 쿠킹에서 뺀 에셋이면 Warning을 남기고, 둘 다 HLOD 없이 이어 간다. 스트리밍
// 레벨에서만 부른다.
//
// 오류(진단은 바깥 레벨의 문맥, Error 로그): 자료나 HLOD 레벨이 없음 NotFound, 표가 규칙에 어긋남
// CorruptData, 열기·읽기 오류, 할당 실패.
Result<void> ReadLevelHlod(LevelHlodCookState& state, AssetId data) noexcept;

// LevelRecodeCells::split이다(user = LevelHlodSplitState*). SplitLevelForStreaming으로 나눈 뒤 읽은
// HLOD를 셀로 나눠 cells와 streaming의 partition.cells 뒤에 잇는다. 대신할 셀이 없어진 Actor는
// 뺀다. 낡은 결과면 알린다(CheckStaleHlod). 한 번도 굽지 않은 레벨에 기본 HLOD 층이 있으면 Info
// 로그를 남긴다.
//
// 오류(진단은 문제가 있는 레벨의 문맥, Error 로그): SplitLevelForStreaming의 오류, 낡은 결과
// InvalidArgument(failOnStale일 때), HLOD 레벨에 배치나 Level Script가 있거나 Actor가 굽기 결과와
// 짝이 맞지 않음 CorruptData, 셀로 놓을 수 없는 상자 InvalidArgument, 본문 해석·검증·객체 접근
// 오류, 할당 실패.
Result<void> SplitLevelWithHlod(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle level, Array<RootRef<Level>>& cells,
                                void* user) noexcept;

// HLOD 셀의 본문이 다른 레벨의 entity를 가리키지 않는지 본다(parts는 셀 번호 순). 그런 행은 레벨의
// 콘텐츠 해시에 들어가, HLOD가 없는 서버와 클라이언트의 해시가 갈린다(Docs/Design/Hlod 5.1절 8).
// 오류(진단은 HLOD 레벨의 문맥): CorruptData.
Result<void> CheckHlodParts(const LevelHlodSplitState& state,
                            Span<const LevelRecodePart> parts) noexcept;

} // namespace rocks::level_detail
