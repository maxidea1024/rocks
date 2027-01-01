#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Text/String.h>
#include <LevelAssetsEditor/LevelPlacementCook.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabRevision.h>
#include <WorldBody/WorldBody.h>
#include <WorldBodyEditor/WorldBodyCookKey.h>

// PrefabAsset 쿠킹 처리기다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C4 — 쿠킹 평탄화). 편집기
// 원천(기준·중첩·override)을 쿠커 공급으로 Editor 구성 해석해 펼친 원형을 얻고, EditorOnly 노드를
// 뺀 Cooked 원형(CookPrefabArchetype)을 쿠킹 칸(cookedRevision·cookedPaths·cookedNodePaths·
// cookedAliases·cookedPathAliases)과 Cooked 본문으로 쓴다. 게임은 사슬을 걷지 않고 그 칸으로 같은
// 원형을 만든다.
// - 원형 진단(ResolveIssues) 가운데 Cooked 적용이 거부하는 코드(IsPrefabCookedRejectedIssue — 고아·
//   타입·검토 등)는 쿠킹 오류다(편집기는 Warning으로 연다). 나머지(이름 겹침 고치기·사라진 노드
//   참조 경고)는 Warning 로그다(게임도 받는다 — 16.37.3절 B8).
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
// - 레벨 배치 쿠커(LevelPlacementCooker — 16.37.3절 B3)이기도 하다: 레벨 쿠킹이 PrefabPlacement
//   원소마다 부르면 baseRevision을 쿠킹 키로 바꾸고, 배치 집합을 편집기·쿠킹 원형 위에서 검사하고,
//   쿠킹 원형에서 빠진 노드의 항목을 뺀다. 쿠킹 원천(편집기 원형·쿠킹 키·쿠킹 원형)은 (prefab,
//   편집기 원형 키)마다 기억해 prefab 쿠킹과 레벨 쿠킹이 함께 쓴다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   PrefabCookProcessor prefab(allocator);
//   if (auto registered = RegisterPrefabCookProcessor(&prefab, table); !registered) {
//       return registered;
//   }
//   if (auto linked = RegisterPrefabPlacementCooker(level, prefab); !linked) { return linked; }
namespace rocks {

class LevelCookProcessor;
class ScriptClassCookSource;
struct PrefabCookedArchetype;

// 프리팹 처리기 정체성이다(출력 의미가 바뀌면 버전 Guid를 바꾼다 — PrefabCookFlattenVersion과
// 함께). 판 4: 콘텐츠 해시를 준다(Docs/Design/GameNetworking 6.69절).
inline constexpr NuggetProcessorId PrefabCookProcessorId{
    Guid{0x524f434b50524643ull, 0x0000000000000001ull},
    Guid{0x524f434b50524656ull, 0x0000000000000004ull}};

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
class ROCKS_PREFABEDITOR_API PrefabCookProcessor final : public CookProcessor,
                                                         public LevelPlacementCooker {
public:
    explicit PrefabCookProcessor(Allocator& allocator) noexcept;

    PrefabCookProcessor(const PrefabCookProcessor&) = delete;
    PrefabCookProcessor& operator=(const PrefabCookProcessor&) = delete;

    NuggetProcessorId Identity() const noexcept override {
        return PrefabCookProcessorId;
    }

    // 대상에서 색인 Hard 의존을 따라 걸은 PrefabAsset 항목(대상 포함 — 대표 타입이 PrefabAsset인
    // 것만 따라간다)의 Prefab.BodyType 태그 타입 행(WorldBodyCookKeyRows::Write), 해석할 수 없는
    // 태그 값 수, 평탄화 판(PrefabCookFlattenVersion), 그 타입 가운데 Sparks 클래스의 코드
    // digest 목록을 쓴다. 언제나 참이다. 오류: 등록 전 InvalidArgument, 걷기 한도
    // CapacityExceeded, 클래스 공급의 오류, 할당 실패.
    Result<bool> WriteDerivedKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                 const AssetIndex& index) const noexcept override;

    Result<void> Cook(CookContext& context) const noexcept override;

    // prefab이 만들 수 있는 Sparks 클래스가 함수에서 쓰는 하드 에셋을 쿠킹 대상에 넣는다
    // (Docs/Design/ScriptRuntime/54-EI11.ko.md 54.4절). 저장한 의존에는 없다. 공급이 없으면
    // 아무것도 더하지 않는다.
    Result<void> AppendCookDependencies(const AssetIndexEntry& entry,
                                        Array<AssetId>& out) const noexcept override;

    // Sparks 클래스의 쿠킹 입력 공급을 건다(null이면 뗀다 — LevelCookProcessor와 같은 규칙).
    // 공급은 처리기보다 오래 살거나 먼저 뗀다. 프로그램을 닫기 전에 떼고 새 프로그램으로 다시
    // 건다(부를 때마다 ReleaseTypes를 한다). 쿠킹 사이에만 부른다.
    //
    // 사용 예: processors.prefab.SetScriptClassCookSource(scripts.KeySource());
    void SetScriptClassCookSource(const ScriptClassCookSource* source) noexcept;

    // 기억한 쿠킹 원천·원형·지문을 버린다. 원형은 본문 타입의 TypeLease를 쥐므로 그 타입의 등록을
    // 해제하거나 TypeRegistry를 없애기 전에 부른다. 쿠킹 사이에만 부른다.
    void ReleaseTypes() noexcept;

    // spawn 한 번이 Hard 닫힘 전체를 상주시킨다(닫힘의 개수 경고 PrefabDependencyBudget과 따로,
    // 크기는 프로파일의 예산이 막는다).
    bool BudgetsHardDependencies() const noexcept override {
        return true;
    }

    // 서버와 클라이언트가 같은 prefab을 쿠킹했는지 접속할 때 견준다(GameNetworking 6.69절).
    bool HasContentHash() const noexcept override {
        return true;
    }

    // prefab은 언어별 에셋 판을 가질 수 없다(Docs/Design/Localization 6.5절 LZ5d2c — 레벨 배치가
    // 원본 prefab id·쿠킹 revision으로 원형을 맞추고 원형 안 base·nested id가 원본이다).
    bool AcceptsLocalizedVariants() const noexcept override {
        return false;
    }

    // 레벨 level의 배치 쿠커 키다(16.37.3절 B5): 레벨의 색인 Hard 의존 가운데 대표 타입이
    // PrefabAsset인 것에서 시작해 Hard 의존을 따라 걸은 prefab들의 행·해석할 수 없는 태그 값 수·
    // 평탄화 판이다(WriteDerivedKey와 같은 걷기·행). 오류: 등록 전 InvalidArgument, 걷기 한도
    // CapacityExceeded, 할당 실패.
    Result<void> WritePlacementKey(NuggetKeyWriter& writer, const AssetIndexEntry& level,
                                   const AssetIndex& index) const noexcept override;

    // 저장한 기준 revision이 지금 원형과 다른 배치면 그 prefab과 인스턴스를 돌려준다.
    Result<LevelStalePlacement>
    FindStalePlacement(CookContext& context,
                       const InstancedStruct<>& element) const noexcept override;

    // PrefabPlacement 원소 element를 쿠킹 값으로 고친다(16.37.3절 B3 — context는 레벨 쿠킹
    // 문맥). 실패하면 context.failure는 asset = 레벨, related = 원인 prefab이다. 오류: 원소가
    // PrefabPlacement가 아니거나 prefab이 빔·등록 전 InvalidArgument(Error 로그), 쿠킹 원천의 오류
    // (prefab 쿠킹과 같은 진단), NestedInstance 추가 노드 Unsupported·PrefabOverridePathInvalid
    // (PF8b2 전), 편집기 펼치기·EditorOnly 검증·쿠킹 펼치기 오류(그 진단), 번호를 믿을 수 없는
    // payload InvalidArgument·PrefabOverrideNeedsReview, 할당 실패.
    Result<void> CookPlacement(CookContext& context,
                               InstancedStruct<>& element) const noexcept override;

    // 기억한 쿠킹 원천 수다(시험이 본다).
    usize CookSourceCount() const noexcept {
        return sources_.Size();
    }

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
        sources_.Clear();
    }

private:
    // prefab 하나의 쿠킹 원천이다(16.37.3절 B3 "기억" — 편집기 원형 키가 같으면 쿠킹 키·원형도
    // 같다).
    struct CookSource {
        explicit CookSource(Allocator& allocator) noexcept
            : profile(allocator), softUses(allocator), classUses(allocator),
              classAssets(allocator) {
        }

        AssetId prefab{};
        // 쿠킹 대상 프로파일 id다(플랫폼별 값을 그 값으로 풀어 두었다).
        String profile;
        ContentHash editorKey{};
        SharedPtr<const PrefabArchetype> editor;
        ContentHash cookedKey{};
        SharedPtr<const PrefabArchetype> cooked;
        // 쿠킹 원형 본문의 Soft 쓰임과 classAssets다(prefab 쿠킹의 의존 분류 입력).
        Array<WorldBodySoftUse> softUses;
        // 쿠킹 원형 본문의 값이 고른 클래스다.
        Array<TypeId> classUses;
        // 원형이 만들 수 있는 Sparks 클래스가 쓰는 하드 에셋이다(id 순).
        Array<AssetId> classAssets;
    };

    // context의 쿠커 공급으로 prefab의 쿠킹 원천을 얻는다(기억 — 없으면 편집기 해석·진단 판정·쿠킹
    // 키·평탄화). 돌려준 포인터는 다음 PrepareSource까지 유효하다. 실패하면 진단은
    // context.failure다(prefab 쿠킹과 같다 — asset = 쿠킹 대상).
    Result<const CookSource*> PrepareSource(CookContext& context, AssetId prefab) const noexcept;

    // cooked의 노드 타입과 본문 값이 고른 클래스가 쓰는 하드 에셋을 source에 담는다. 오류: 클래스
    // 공급의 오류, 할당 실패.
    Result<void> AddClassAssets(const PrefabCookedArchetype& cooked,
                                CookSource& source) const noexcept;

    // starts에서 걸은 prefab 닫힘의 키 입력을 쓴다(WriteDerivedKey·WritePlacementKey). subject는
    // 로그용이다.
    Result<void> WriteClosureKey(NuggetKeyWriter& writer, Span<const AssetId> starts,
                                 const AssetIndex& index, AssetId subject) const noexcept;

    friend ROCKS_PREFABEDITOR_API Result<void>
    RegisterPrefabCookProcessor(void* state, CookProcessorTable& table) noexcept;

    Allocator* allocator_;
    // 등록이 건다(처리기 표의 등록소 — 바뀌면 원형 캐시·지문 기억을 비운다).
    TypeRegistry* types_ = nullptr;
    // Editor 구성 원형 캐시다(키에 contentRevision이 들어 낡은 원형을 막는다).
    mutable PrefabArchetypeCache archetypes_;
    WorldBodyCookKeyRows rows_;
    const ScriptClassCookSource* scriptClasses_ = nullptr;
    uint32 flattenVersion_ = PrefabCookFlattenVersion;
    usize closureLimit_ = MaxPrefabCookClosure;
    usize budget_ = PrefabCookHardDependencyBudget;
    // 쿠킹 원천 기억이다(처리기 수명 — SetTestLimits·등록소 바뀜이 비운다).
    mutable Array<CookSource> sources_;
};

// state(PrefabCookProcessor*)를 PrefabAsset 처리기로 table에 등록하고 table의 TypeRegistry를
// 처리기에 건다. 처리기는 표보다 오래 산다. 오류: null state InvalidArgument,
// CookProcessorTable::Register의 오류(이미 등록 AlreadyExists 등).
ROCKS_PREFABEDITOR_API Result<void> RegisterPrefabCookProcessor(void* state,
                                                                CookProcessorTable& table) noexcept;

// prefab을 level의 PrefabPlacement 배치 쿠커로 건다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절
// B1 — 제품 RegisterProductCookProcessors가 부른다). prefab은 level보다 오래 산다. 오류:
// LevelCookProcessor::AddPlacementCooker의 오류(이미 건 타입 AlreadyExists 등).
ROCKS_PREFABEDITOR_API Result<void>
RegisterPrefabPlacementCooker(LevelCookProcessor& level, PrefabCookProcessor& prefab) noexcept;

} // namespace rocks
