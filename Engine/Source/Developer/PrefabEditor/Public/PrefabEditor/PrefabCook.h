#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabRevision.h>
#include <WorldBodyEditor/WorldBodyCookKey.h>

// PrefabAsset 쿠킹 처리기다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C4 — 쿠킹 평탄화). 편집기
// 원천(기준·중첩·override)을 쿠커 공급으로 Editor 구성 해석해 펼친 원형을 얻고, EditorOnly 노드를
// 뺀 Cooked 원형(CookPrefabArchetype)을 쿠킹 칸(cookedRevision·cookedPaths·cookedNodePaths·
// cookedAliases·cookedPathAliases)과 Cooked 본문으로 쓴다. 게임은 사슬을 걷지 않고 그 칸으로 같은
// 원형을 만든다.
// - 고아·타입 진단(ResolveIssues)이 있는 원형은 쿠킹 오류다(편집기는 Warning으로 연다).
// - 의존은 Cooked 본문 Soft 쓰임을 쿠킹 색인으로 다시 분류한 것이다(PrefabReferenceRules). 기준·
//   중첩 prefab은 import하지 않는다. 쿠킹 의존은 대상의 편집기 Hard 닫힘(Soft는 닫힘 구성원의 Soft
//   의존까지)의 부분집합이어야 한다(아니면 MissingDependency — 다시 저장 안내).
// - Hard 닫힘이 PrefabCookHardDependencyBudget을 넘으면 쿠킹 경고 PrefabDependencyBudget이다.
// - 쓰기는 에디터 객체의 칸을 잠깐 쿠킹 값으로 바꾸고 쓴 뒤 되돌린다(성공·실패 모두). 본문 bulk는
//   패키지 안이다(게임 해석이 Package::BulkBytes로 읽는다).
// - cookKey 유도 입력(WriteDerivedKey)은 대상에서 색인 Hard 의존을 따라 걸은 prefab들(대상 포함)의
//   Prefab.BodyType 태그 타입 행(레벨 처리기와 같은 행 — WorldBodyCookKeyRows)과
//   PrefabCookFlattenVersion이다. 중첩 prefab 본문 타입 기본값만 바뀌어도 바깥 prefab이 다시
//   쿠킹된다(Hard 전파는 유도 키를 옮기지 않는다).
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   PrefabCookProcessor prefab(allocator);
//   if (auto registered = RegisterPrefabCookProcessor(&prefab, table); !registered) {
//       return registered;
//   }
namespace rocks {

// 프리팹 처리기 정체성이다(출력 의미가 바뀌면 버전 Guid를 바꾼다 — PrefabCookFlattenVersion과
// 함께).
inline constexpr NuggetProcessorId PrefabCookProcessorId{
    Guid{0x524f434b50524643ull, 0x0000000000000001ull},
    Guid{0x524f434b50524656ull, 0x0000000000000002ull}};

// 쿠킹 prefab Hard 닫힘 예산이다(Docs/Design/Prefab 4.3절 — 넘으면 쿠킹 경고, 게시는 막지 않는다).
inline constexpr usize PrefabCookHardDependencyBudget = 1024;

// 쿠킹 닫힘 걷기 한도다(의존 부분집합 판정·예산·유도 키 — 넘으면 CapacityExceeded).
inline constexpr usize MaxPrefabCookClosure = 65536;

// GeneratedType<PrefabAsset>에 등록한다. 한 스레드에서 쓴다(쿠킹 실행기와 같다 — 원형 캐시·지문
// 기억이 바뀐다). 등록이 건 TypeRegistry는 처리기보다 오래 산다. Cook 오류(진단은 context.failure):
// 문맥 칸 없음 InvalidArgument, PrefabAsset이 아님 TypeMismatch, 편집기 해석 오류(그 진단 — 걷기·
// 펼치기), 고아·타입 진단 InvalidArgument(첫 진단 코드), EditorOnly 검증 위반(CookPrefabArchetype),
// Required 대상 없음·닫힘 밖 대상 MissingDependency, 닫힘 걷기 한도 CapacityExceeded, 의존 열기
// 오류, 쓰기 오류, 되돌리기 오류, 할당 실패.
class ROCKS_PREFABEDITOR_API PrefabCookProcessor final : public CookProcessor {
public:
    explicit PrefabCookProcessor(Allocator& allocator) noexcept;

    PrefabCookProcessor(const PrefabCookProcessor&) = delete;
    PrefabCookProcessor& operator=(const PrefabCookProcessor&) = delete;

    NuggetProcessorId Identity() const noexcept override {
        return PrefabCookProcessorId;
    }

    // 대상에서 색인 Hard 의존을 따라 걸은 PrefabAsset 항목(대상 포함 — 대표 타입이 PrefabAsset인
    // 것만 따라간다)의 Prefab.BodyType 태그 타입 행(WorldBodyCookKeyRows::Write), 해석할 수 없는
    // 태그 값 수, 평탄화 판(PrefabCookFlattenVersion)을 쓴다. 언제나 참이다. 오류: 등록 전
    // InvalidArgument, 걷기 한도 CapacityExceeded, 할당 실패.
    Result<bool> WriteDerivedKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                 const AssetIndex& index) const noexcept override;

    Result<void> Cook(CookContext& context) const noexcept override;

    // 편집기 원형 캐시다(같은 명령의 다른 prefab이 같은 중첩을 다시 해석하지 않는다 — 시험이 본다).
    const PrefabArchetypeCache& Archetypes() const noexcept {
        return archetypes_;
    }

    // 시험용 내부 인자다: 평탄화 판, 닫힘 걷기 한도, Hard 예산을 바꾼다(제품 호스트는 부르지
    // 않는다).
    void SetTestLimits(uint32 flattenVersion, usize closureLimit, usize budget) noexcept {
        flattenVersion_ = flattenVersion;
        closureLimit_ = closureLimit;
        budget_ = budget;
    }

private:
    friend ROCKS_PREFABEDITOR_API Result<void>
    RegisterPrefabCookProcessor(void* state, CookProcessorTable& table) noexcept;

    Allocator* allocator_;
    // 등록이 건다(처리기 표의 등록소 — 바뀌면 원형 캐시·지문 기억을 비운다).
    TypeRegistry* types_ = nullptr;
    // Editor 구성 원형 캐시다(키에 contentRevision이 들어 낡은 원형을 막는다).
    mutable PrefabArchetypeCache archetypes_;
    WorldBodyCookKeyRows rows_;
    uint32 flattenVersion_ = PrefabCookFlattenVersion;
    usize closureLimit_ = MaxPrefabCookClosure;
    usize budget_ = PrefabCookHardDependencyBudget;
};

// state(PrefabCookProcessor*)를 PrefabAsset 처리기로 table에 등록하고 table의 TypeRegistry를
// 처리기에 건다. 처리기는 표보다 오래 산다. 오류: null state InvalidArgument,
// CookProcessorTable::Register의 오류(이미 등록 AlreadyExists 등).
ROCKS_PREFABEDITOR_API Result<void> RegisterPrefabCookProcessor(void* state,
                                                                CookProcessorTable& table) noexcept;

} // namespace rocks
