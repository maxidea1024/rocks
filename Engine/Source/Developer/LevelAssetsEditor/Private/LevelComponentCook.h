#pragma once

#include <AssetCooker/CookBulkSource.h>
#include <AssetCooker/CookProcessor.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssetsEditor/LevelComponentCookInput.h>
#include <LevelAssetsEditor/LevelComponentDataCooker.h>

#include "LevelComponentRows.h"

// 레벨 쿠킹의 componentData 행 쿠킹이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.4절 —
// LevelCookProcessor::Cook이 부른다). 쿠커가 하나도 없으면 NoteUncookedLevelComponentTypes만
// 부른다. 있으면 순서: ReadLevelComponentCookRows(Cook 시작·에디터 본문 읽기 전 — 표 검사·읽기·
// 풀기) → LocateLevelComponentRows(다시 쓰기 콜백 — Strip 전 노드 찾기) → CookLevelComponentRows
// (다시 쓰기 콜백 — 인코딩 뒤 행마다 쿠커) → PlaceLevelComponentRows(본문 뒤 — sidecar 배치·
// codec). 실패는 모두 context.failure 진단(asset = 레벨, detail = 행 색인이거나 행과 무관하면
// LevelComponentDataNoRow)과 그 오류이고, 할당 실패 말고는 Error 로그가 있다.
namespace rocks::level_detail {

// 에디터 행이 온 곳이다. 쿠킹하는 레벨의 셀에 구운 안쪽 레벨의 행이면 그 레벨이다(Docs/Design/
// WorldStreaming 3.8절).
struct LevelComponentRowOwner {
    // 행이 든 레벨의 쿠킹 문맥이다(쿠커의 색인 항목·bulk와 진단의 레벨).
    CookContext* context = nullptr;
    // 그 레벨 에디터 표의 행 색인이다(진단 detail).
    usize rowIndex = 0;
};

// 쿠킹한 행 하나다(배치 전 — row의 data·codec·rawBytes는 배치가 채운다). bytes·packed는 쿠킹
// 패키지 쓰기 끝까지 산다(bulk가 빌린다 — PlaceLevelComponentRows 뒤에는 state.cooked에 행을
// 더하거나 빼지 않는다).
struct LevelComponentCooked {
    explicit LevelComponentCooked(Allocator& allocator) noexcept
        : row(allocator), bytes(allocator), packed(allocator) {
    }

    LevelComponentData row;
    Array<uint8> bytes;
    Array<uint8> packed;
    LevelComponentRowOwner owner;
};

// 쿠킹 행이 없는(쿠커가 빈 byte를 낸) 행 너겟의 cooked 색인 표지다.
inline constexpr usize LevelComponentNoCooked = NumericLimits<usize>::Max();

// 미적중으로 쿠킹해 넣을 행 너겟 하나다(쿠킹 패키지를 다 쓴 뒤 StoreLevelComponentNuggets가
// 넣는다).
//   key    — 행 너겟 키
//   cooked — state.cooked 색인(빈 byte면 LevelComponentNoCooked — 빈 값을 넣는다)
//   owner  — 에디터 행이 온 곳(진단)
struct LevelComponentNuggetPut {
    ContentHash key{};
    usize cooked = LevelComponentNoCooked;
    LevelComponentRowOwner owner;
};

// 레벨 하나의 componentData 쿠킹 상태다(Cook 동안 산다).
struct LevelComponentCookState {
    LevelComponentCookState(Allocator& allocator, CookContext& cookContext,
                            Span<const LevelComponentDataCookerRow> cookerRows) noexcept
        : context(&cookContext), cookers(cookerRows), pending(allocator), rows(allocator),
          nodes(allocator), owners(allocator), sourceless(allocator), cooked(allocator),
          puts(allocator) {
    }

    CookContext* context = nullptr;
    // 노드 형별 쿠커다(TypeId 순).
    Span<const LevelComponentDataCookerRow> cookers;
    // 참이면 읽지 못한 행과 고아 행을 Error 로그만 남기고 뺀다(Tryout). 거짓이면 그 행에서 멈춘다.
    bool skipsBadRows = false;
    // 읽어 푼 에디터 행이다(키 순 — rows가 이 byte·경로를 빌린다).
    Array<LevelComponentPending> pending;
    // 쿠커 입력의 행 표다(키 순 — 처음은 pending과 같은 순서이고, 구운 안쪽 레벨의 행을 더한다).
    Array<LevelComponentCookRow> rows;
    // 행마다 Strip 전에 찾은 임시 Registry 노드다(rows와 같은 순서 — LocateLevelComponentRows).
    Array<ObjectHandle> nodes;
    // 행마다 온 곳이다(rows와 같은 순서).
    Array<LevelComponentRowOwner> owners;
    // 편집 행이 없는 노드의 키다(CooksWithoutEditData — rows가 경로를 빌린다).
    Array<EntityRef> sourceless;
    // 쿠킹한 행이다(키 순).
    Array<LevelComponentCooked> cooked;
    // 미적중 행 너겟이다(행 순).
    Array<LevelComponentNuggetPut> puts;
};

// 쿠커가 하나도 없을 때다: table의 형마다 Info 한 줄로 모든 행을 뺀다(읽지 않는다 — TNR13a 동작).
void NoteUncookedLevelComponentTypes(CookContext& context,
                                     Span<const LevelComponentData> table) noexcept;

// table(에디터 LevelAsset의 componentData 사본)을 검사하고(CheckLevelComponentDataTable) 행 byte를
// 모두 읽어 풀어 state에 둔다. 오류: 표 위반 CorruptData(진단 CorruptPackage), 행 읽기·풀기 오류
// (진단 CorruptPackage·detail 행 색인, Error 로그), 할당 실패.
Result<void> ReadLevelComponentCookRows(LevelComponentCookState& state,
                                        Span<const LevelComponentData> table) noexcept;

// LevelRecodeComponentData::locate다(user = LevelComponentCookState*). Strip 전 level 아래에서
// 행마다 노드를 찾아 state.nodes에 둔다. 클래스가 더는 선언하지 않는 Component의 행은 뺀다(Warning
// 하나 — 에디터 열기와 같다). 오류: 고아 행(entity가 레벨에 없음·경로가 풀리지 않음)
// CorruptData(진단 CorruptPackage·detail 행 색인), Actor 표 만들기 오류(detail
// LevelComponentDataNoRow) — 둘 다 Error 로그, 할당 실패.
Result<void> LocateLevelComponentRows(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle level, const WorldBodyStage& stage,
                                      void* user) noexcept;

// state의 rows·nodes·owners를 키 순으로 맞춘다(구운 안쪽 레벨의 행을 더한 뒤). 오류: 할당 실패.
Result<void> SortLevelComponentRows(LevelComponentCookState& state) noexcept;

// LevelRecodeComponentData::cook이다(user = LevelComponentCookState*). Cooked 본문(nodes)에 실린
// 노드의 행을 그 형의 쿠커로 쿠킹해 state.cooked에 둔다(실리지 않은 노드의 행은 형이 달라도
// 버린다). 먼저 편집 행이 없는 노드의 빈 행을 더한다(CooksWithoutEditData를 준 쿠커의 형만 —
// 7.4절). 버린 행 수와 쿠커가 없는 형은 Info다. 오류: 노드 형 다름 CorruptData(진단
// CorruptPackage), 형 조회·base 사슬 조회 오류(사슬이 너무 길면 CorruptData), 쿠커 형에 런타임 hook
// 없음 Unsupported, hook 유무 조회 오류, 쿠커 오류(쿠커 진단 유지 — 너겟 키 쓰기 포함), 쿠킹 byte
// 상한 초과 CapacityExceeded, verify 불일치 NuggetMismatch(InvalidArgument), required 너겟의 조회·
// 넣기 실패(모두 Error 로그, 진단 detail 행 색인), 할당 실패. context.nuggets가 있으면 행마다
// 너겟을 먼저 찾는다(7.5절 — 적중이면 쿠커를 부르지 않는다, 아닌 너겟 실패는 Warning).
Result<void> CookLevelComponentRows(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle level, Span<const ObjectHandle> nodes,
                                    void* user) noexcept;

// 쿠킹 패키지를 다 쓴 뒤 미적중 행 너겟을 넣는다(7.5절 세부 — state.cooked의 byte를 옮겨 간다.
// 그 뒤로 state.cooked byte를 쓰지 않는다). 넣기 실패는 required면 그 오류, 아니면 Warning이고,
// Conflict는 verify면 NuggetMismatch(InvalidArgument — Error 로그), 아니면 Warning이다(진단 detail
// 행 색인). 너겟 캐시가 없으면 아무것도 하지 않는다.
Result<void> StoreLevelComponentNuggets(LevelComponentCookState& state) noexcept;

// state.cooked 행을 bulk에 Sidecar 배치로 더하고(packBulk면 Zstd frame) 최종 행을 out(키 순)에
// 둔다. 오류: 압축·bulk 오류(Error 로그), 할당 실패(진단 detail 행 색인).
Result<void> PlaceLevelComponentRows(LevelComponentCookState& state, bool packBulk,
                                     CookChainedBulkSource& bulk,
                                     Array<LevelComponentData>& out) noexcept;

} // namespace rocks::level_detail
