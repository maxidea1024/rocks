#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ClassDefaults.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabAsset.h>
#include <Prefab/PrefabRevision.h>

// 기준·중첩 있는 prefab의 해석 입력 모으기다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.5절·
// 15.13절 PF6b). 걷기는 Game 스레드에서 prefab 사슬을 따라가며 순환·깊이·노드 수를 판정하고 해석
// 키를 후위로 센 뒤, 캐시에 없는 prefab의 입력만 복사한다. 결과는 패키지와 무관한 값이라 펼치기
// (PF6c)가 어느 스레드에서나 쓴다.
namespace rocks {

class NamePool;
class PrefabWorld;

// prefab 공급이다(Game 스레드). with는 asset의 대표 PrefabAsset과 소속 Package를 빌린 동안 visit를
// 한 번 부르고 그 결과를 돌려준다 — 포인터를 visit 밖으로 내보내지 않는다(객체 Borrow 규칙).
// 찾지 못하면 그 오류(편집기 열기·게임 상주 lease의 오류), 대표 객체가 PrefabAsset이 아니면
// TypeMismatch다. failure는 공급이 채우는 진단이다(visit의 실패는 visit가 채운다).
// memoRevisionsMayChange는 캐시가 모르는 사이 prefab 내용이 바뀔 수 있는지다(편집기 — 저장이
// Forget을 부르지 않는다). 참이면 키 메모를 쓸 때 끝나지 않은 의존마다 지금 contentRevision을
// 대조한다(with 한 번씩). 거짓이면 대조하지 않는다(게임 — 내용은 패키지 Discard로만 바뀌고 그것이
// Forget을 부른다). 어느 쪽이든 2단계 복사가 낡은 메모를 잡는다(15.13절 다시 걷기).
//
// 사용 예(시험 공급 감싸개 — 걸은 prefab 수를 센다):
//   PrefabResolveSources counted{&CountingWith, &state};
struct PrefabResolveSources {
    using Visit = Result<void> (*)(const Package& package, const PrefabAsset& asset,
                                   void* context) noexcept;

    Result<void> (*with)(AssetId asset, Visit visit, void* context, AssetDiagnostic* failure,
                         void* user) noexcept = nullptr;
    void* user = nullptr;
    bool memoRevisionsMayChange = true;
    // 공급 Registry의 Name 토큰 pool이다(펼치기의 임시 Registry가 쓴다 — override 집합의 Name과
    // 본문 intern이 같은 pool이어야 한다, 15.16절). 게임은 AssetManager Registry, 편집기는
    // EditorPackageSet Registry의 pool이다. 해석이 끝날 때까지 살아야 하고, 다른 스레드의 펼치기에
    // 넘기려면 그 pool의 allocator가 thread-safe여야 한다(NamePool 계약 — 15.17절).
    NamePool* names = nullptr;
};

// 모은 입력 하나다: 캐시에 있던 원형(archetype) 또는 복사한 입력(input) 가운데 하나다.
struct PrefabResolveEntry {
    AssetId asset{};
    ContentHash key{};
    SharedPtr<const PrefabArchetype> archetype;
    UniquePtr<PrefabArchetypeInput> input;
};

// 걷기 결과다(불변 값 — 패키지와 무관). entries[0]이 뿌리이고 AssetId마다 항목 하나다(대각선
// 공유는 한 번). 뿌리 원형이 캐시에 있으면 항목은 그것 하나다.
struct PrefabResolveInput {
    explicit PrefabResolveInput(Allocator& allocator) noexcept : entries(allocator) {
    }

    AssetId root{};
    ContentHash rootKey{};
    Array<PrefabResolveEntry> entries;
    // 걷기가 sources.names를 옮긴 값이다(쥐지 않는다 — 펼치기가 끝날 때까지 살아야 한다).
    NamePool* names = nullptr;
};

// root의 해석 입력을 모은다(15.13절 두 단계). Game 스레드 전용이다(sources·cache). out은 들어올 때
// 비운다. failure는 들어올 때 비운다. 걷기 실패는 캐시가 기억하지 않고, 캐시의 (root, 진단 코드,
// related) 기록으로 Error 로그를 한 번만 남긴다(캐시에 기억한 해석 실패를 돌려줄 때는 로그 없음 —
// 첫 해석이 남겼다). 걷기가 성공하면 root의 기록을 지운다 — 고친 뒤 다시 깨지면 다시 남긴다. 캐시
// 하나는 구성 하나에 쓴다 — 키 메모는 센 구성을 담아 다른 구성의 걷기가 쓰지 않는다.
//
// 1. 머리 걷기(깊이 우선 — 기준 → nested 순 → overrides.added NestedInstance 순 →
//    nested[i].overrides.added NestedInstance): 처음 만난 AssetId마다 ValidatePrefabComposition
//    (Loaded)과 머리(키 입력 표·자식 목록·자기 몫 노드 수) 복사. 이미 끝난 AssetId(이 걷기의 완료
//    표 — 캐시 키 메모에서 옮긴 의존 포함)는 내려가지 않고 그 높이·사슬 길이·노드 추정으로
//    판정한다. 캐시 적중 원형은 이 단계에서 보지 않는다(키를 알아야 찾는다 — 메모가 그 몫이다).
//    자식이 끝나면 키를 센다(ComputePrefabResolvedRevision — 기준 키·참조 키). 기준·중첩 있는
//    prefab은 키 메모를 캐시에 남긴다(할당 실패는 메모 없이 계속). 메모를 쓸 때는(sources.
//    memoRevisionsMayChange면) 아직 끝나지 않은 의존마다 지금 contentRevision을 대조한다(with 한
//    번 — 키 재계산·머리 복사 없음). 바뀌었으면(저장) 그 의존을 Forget하고 처음 만남으로 걷는다.
//    메모가 지금 걷기와 어긋나면(의존이 스택에 있음·끝난 의존의 키가 다름) 그 메모를 조용히 버리고
//    처음 만남으로 걷는다(정상 흐름이다 — 로그 없음).
// 2. 입력 모으기(뿌리부터 너비 우선): (AssetId, 키) 원형이 캐시에 있으면 담고 내려가지 않는다.
//    기억한 실패면 그 오류다. 없으면 CopyPrefabArchetypeInput으로 복사하고, 복사한 입력의 자식으로
//    내려간다(자식 키는 완료 표). 복사한 contentRevision이 키를 센 값과 다르면 메모가 낡았다 — 그
//    prefab을 Forget하고 처음부터 한 번 더 걷는다(또 어긋나면 Busy).
//
// 사용 예(PF6c 조회 길):
//   PrefabResolveInput input(allocator);
//   if (auto collected = CollectPrefabResolveInput(sources, cache, allocator, types, configuration,
//                                                  id, input, &diagnostic);
//       !collected) {
//       return collected;
//   }
//
// 오류(failure 진단 — asset은 가리킨 prefab, related는 문제의 prefab): sources.with null·root null
// InvalidArgument, 뿌리 공급 오류(그대로), 기준 공급 실패 그 오류·PrefabMissingBase, 중첩·추가 중첩
// 공급 실패 그 오류·PrefabMissingNested, 공급이 TypeMismatch·CorruptData면 그 오류·CorruptPackage
// (asset은 그 prefab, related는 가리킨 쪽), ValidatePrefabComposition의 오류, 순환 CorruptData·
// PrefabCycle, 기준 사슬 MaxPrefabBaseDepth·중첩 깊이 MaxPrefabNestingDepth 초과 CapacityExceeded·
// PrefabDepthExceeded, 노드 추정 MaxPrefabInstanceNodes 초과 CapacityExceeded·PrefabNodeLimit,
// ComputePrefabResolvedRevision의 오류, 기억한 실패(그 오류·진단 코드), CopyPrefabArchetypeInput의
// 오류, 다시 걸어도 내용이 키와 어긋남 Busy, 할당 실패.
ROCKS_PREFAB_API Result<void>
CollectPrefabResolveInput(const PrefabResolveSources& sources, PrefabArchetypeCache& cache,
                          Allocator& allocator, TypeRegistry& types,
                          ClassDefaultsConfiguration configuration, AssetId root,
                          PrefabResolveInput& out, AssetDiagnostic* failure = nullptr) noexcept;

// 머리 걷기의 뿌리 입력이다(저장할 새 칸 — 패키지 객체가 아니다, Docs/Design/Prefab 15.29.3절).
// 가리키는 값이 살아 있는 동안 쓴다. overrides가 null이면 빈 집합이다. contentRevision은 키 계산
// 입력일 뿐이다(저장 전이라 아직 세지 않았으면 0이어도 된다 — 판정에는 쓰지 않는다).
struct PrefabChainRoot {
    AssetId asset{};
    ContentHash contentRevision{};
    uint32 objectCount = 0;
    Span<const WorldBodyType> bodyTypes;
    Span<const WorldBodySubobject> bodySubobjects;
    AssetId base{};
    const PrefabOverrideSet* overrides = nullptr;
    Span<const PrefabPlacement> nested;
};

// 걷기가 센 뿌리의 직접 자식 하나다(키 참조 차례의 한 행 — CheckPrefabResolveChain keys).
// base는 기준 자리인지다(아니면 참조 키 — nested·추가 중첩).
struct PrefabChainChild {
    AssetId asset{};
    ContentHash key{};
    bool base = false;
};

// 저장 전 판정 걷기가 센 키다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G6 — 묶음 복제가
// 사본 키를 셀 때 묶음 밖 자식의 지금 키를 얻는다). root는 뿌리 키다. children은 뿌리의 직접 자식을
// 키 참조 차례(기준 → nested 차례 → overrides.added NestedInstance 차례 →
// nested[i].overrides.added NestedInstance — 같은 prefab이 여러 번이면 그만큼)로 담는다.
struct PrefabChainKeys {
    explicit PrefabChainKeys(Allocator& allocator) noexcept : children(allocator) {
    }

    ContentHash root{};
    Array<PrefabChainChild> children;
};

// 저장 전 순환·깊이·노드 수 판정이다(Docs/Design/Prefab 15.29.3절 7 — CollectPrefabResolveInput의
// 1단계 머리 걷기만). 뿌리 머리는 root 값이고(공급으로 읽지 않는다), 자식은 sources로 읽는다.
// 자식이 root.asset에 다시 닿으면 뿌리가 스택에 있으므로 순환이다(저장할 새 칸으로 판정 — 패키지에
// 있는 옛 칸이 아니다). 입력 복사(2단계 — 패키지 bulk 읽기)·키 메모·캐시는 없다(호출자 캐시를
// 바꾸지 않는다). Game 스레드 전용이다(sources). 실패하면 Error 로그를 남긴다. failure는 들어올 때
// 비운다. keys가 있으면 성공할 때 걷기가 센 뿌리 키와 직접 자식 키를 담는다(완료 표를 그대로
// 읽는다 — 키를 다시 세지 않는다). 실패하면 비운다.
//
// 사용 예(편집기 저장):
//   PrefabChainRoot root{asset, ContentHash{}, objectCount, types, subobjects, base, &overrides,
//                        nested.View()};
//   if (auto checked = CheckPrefabResolveChain(sources, allocator, types, configuration, root,
//                                              failure);
//       !checked) {
//       return checked;   // PrefabCycle은 CorruptData — 저장이 InvalidArgument로 바꾼다
//   }
//
// 오류(failure 진단): sources.with null·root.asset 빔 InvalidArgument, CollectPrefabResolveInput
// 1단계의 오류(공급 실패 PrefabMissingBase·PrefabMissingNested, 손상 CorruptPackage, 자식의
// ValidatePrefabComposition 오류, 순환 CorruptData·PrefabCycle, 깊이 CapacityExceeded·
// PrefabDepthExceeded, 노드 추정 CapacityExceeded·PrefabNodeLimit, 키 계산 오류), 할당 실패.
ROCKS_PREFAB_API Result<void> CheckPrefabResolveChain(const PrefabResolveSources& sources,
                                                      Allocator& allocator, TypeRegistry& types,
                                                      ClassDefaultsConfiguration configuration,
                                                      const PrefabChainRoot& root,
                                                      AssetDiagnostic* failure = nullptr,
                                                      PrefabChainKeys* keys = nullptr) noexcept;

// 펼치기 결과다(15.16·15.20절). root는 뿌리 원형, resolved는 이 해석이 새로 만든 원형 전부(해석
// 순서 — 자식 먼저, 뿌리가 마지막, 캐시에 넣을 몫)다. 뿌리가 캐시 원형이면 resolved는 비었다.
struct PrefabResolveOutput {
    explicit PrefabResolveOutput(Allocator& allocator) noexcept : resolved(allocator) {
    }

    SharedPtr<const PrefabArchetype> root;
    Array<SharedPtr<const PrefabArchetype>> resolved;
};

// input(CollectPrefabResolveInput 결과 — 옮겨 받는다)을 펼쳐 원형으로 만든다(15.16·15.17·15.20절).
// 항목을 의존 후위(자식 먼저)로 해석한다: 캐시 원형 항목은 그대로 쓰고, 기준·중첩 칸이 없는 입력은
// ResolvePrefabArchetype, 있으면 펼친다 — 임시 Registry(input.names pool)에 층마다 Stage하고 묶음
// 집합을 적용하고(OverrideApply::ApplyStaged), nested 묶음 노드를 그 instanceGuid로 다시 매기고,
// 끝 검사(펼친 Actor가 아닌 Entity를 가리키는 SoftEntityId를 비움)를 하고, 본문의 crossReferences
// 행을 채운 뒤(강한 자리는 Commit 전 staged 쓰기, weak 자리는 Commit 뒤 — 15.24절) 펼친 노드를
// 다시 인코딩한다(EncodePrefabNodes·FinishPrefabArchetype). 행 대상이 펼침에 없으면 그 자리는
// null이고 진단 {PrefabReferenceToRemovedNode, CrossReference, 행 번호}, 경로 필드가 없으면
// PrefabOverrideOrphaned, 자리가 참조가 아니거나 대상 타입이 다르면 PrefabOverrideTypeMismatch
// 진단이다(Cooked는 뒤 둘을 실패로 바꾸고, EditorOnly 자리 행은 진단 없이 건너뛴다 — 15.25절).
// 새 원형의 Asset()·ResolvedRevision()은
// 그 항목의 (AssetId, 키)다. input 바이트와 types만 쓰므로 어느 스레드에서나 부른다(input.names
// pool은 끝날 때까지 살아야 하고, Game 스레드가 아니면 그 pool allocator가 thread-safe여야 한다).
// out은 들어올 때 비운다. failure는 들어올 때 비운다(asset은 실패한 항목). 한 항목이라도
// 실패하면 전체 실패이고 아무것도 남기지 않는다.
//
// 사용 예(PF6c3 조회 길 — 걷기 뒤):
//   PrefabResolveOutput resolved(allocator);
//   if (auto made = ResolvePrefabResolveInput(allocator, types, configuration, Move(input),
//                                             resolved, &diagnostic);
//       !made) {
//       return made;
//   }
//
// 오류(failure 진단):
// - 계약 위반 InvalidArgument와 Error 로그: 항목 0개, 자식 항목 없음, 캐시 원형 구성 다름,
//   원형도 입력도 없는 항목, input.names null, 입력 모양(기준과 본문·nested·참조 행이 함께 있음,
//   기준 없이 overrides가 있음 — Docs/Design/Prefab 15.21절), 참조 행 모양(본문 없음·referrer
//   범위·경로 단계 수·정규형·대상 경로 길이·대상 경로 첫 원소가 nested가 아님, 같은 주소
//   Entity의 펼친 노드 둘 — 15.24·15.25절).
// - Cooked 해석의 참조 행 고아·타입 진단 InvalidArgument(failure.code가 그 진단)와 Error 로그,
//   참조 행 배열 index가 본문 길이를 넘음 CorruptData와 Error 로그.
// - 펼친 노드 합 MaxPrefabInstanceNodes 초과 또는 부분 그래프 단위 하나가 MaxPrefabNodes 초과
//   CapacityExceeded·PrefabNodeLimit와 Error 로그(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md
//   16.38.1절 E2 — 넘지 않으면 펼친 원형을 MaxPrefabNodes 이하 그래프 목록으로 나눈다).
// - nested 묶음의 다시 매기기 대상 Entity가 바깥 Entity와 겹치고 SoftEntityId를 담을 수 있는 항목이
//   있음 Unsupported·PrefabDuplicateNodeGuid와 Error 로그.
// - ResolvePrefabArchetype·BuildOverridePlan(rejection 진단)·WorldBody 단계·OverrideApply
//   (FailureCode)·RemapStagedEntities·EncodePrefabNodes(Required null 등)·FinishPrefabArchetype의
//   오류, 임시 Registry 닫기 실패(Error 로그), 할당 실패.
ROCKS_PREFAB_API Result<void>
ResolvePrefabResolveInput(Allocator& allocator, TypeRegistry& types,
                          ClassDefaultsConfiguration configuration, PrefabResolveInput&& input,
                          PrefabResolveOutput& out, AssetDiagnostic* failure = nullptr) noexcept;

// 층 원형 가상 뿌리 항목 id의 DeriveGuid 도메인이다(해석 입력 색인 열쇠로만 쓴다 — 결과 원형은 기준
// 표지를 지닌다, Docs/Design/Prefab 15.29.15절).
inline constexpr StringView PrefabLayeredDomain = "Rocks.Prefab.Layered.v1";

// 층 원형이다(Docs/Design/Prefab 15.29.15·15.29.16절, Cooked는 29-Pf8Cook.ko.md 16.37.3절 B9 2):
// base (펼친 기준 원형 — Editor 또는 Cooked, nested도 같은 구성) 위에 set의 NestedInstance 추가
// 노드마다 nested[i](그 prefab의 펼친 원형 — 같은 순서)를 접두 [G] 층으로 펼친 원형 하나다. "기준 +
// NestedInstance 뼈대만 가진 가상 variant"를 ResolvePrefabResolveInput으로 펼치므로(기준·층 원형은
// 캐시 원형 항목 — 그 아래를 걷지 않는다) 층 노드는 원형 노드(경로 [G, …], NodeEntity = 주소
// Entity)이고 층 root 경로 행 transform은 G의 transform이다. 결과는 기준의 (Asset,
// ResolvedRevision)을 지니고 LayeredNested()가 그 NestedInstance 표다. 값·key·삭제· Object 항목은
// 넣지 않는다(추적 spawn이 이 원형 위에 set을 적용한다). 결과를 캐시에 넣지 않는다. names는
// base·nested를 만든 공급과 같은 pool이어야 한다. leases(null 가능)는 결과 원형이 사는 동안 쥘 상주
// lease다(게임 형태 공급의 기준·층 lease — 성공 실패와 무관하게 계약 검사를 지나면 옮겨 가고 배열은
// 빈다). lease를 쥔 원형은 게임 형태 PrefabWorld 추적 항목만 쥐어야 한다(AssetManager가 원형보다
// 오래 산다 — B9 3). Game 스레드에서 부른다.
//
// 사용 예(편집기 열기):
//   auto layered = MakePrefabLayeredArchetype(allocator, types, names, base, overrides,
//                                             nestedArchetypes.View(), nullptr, &diagnostic);
//
// 오류(failure 진단 — asset은 기준 에셋 또는 실패한 층 prefab): 계약 위반 InvalidArgument와 Error
// 로그(base·names null, 층 원형인 base·nested, base와 구성이 다른 nested, NestedInstance 수와
// nested 수 다름 또는 0, nested[i] 에셋이 i번째 NestedInstance prefab이 아님, 같은 prefab의 두 원형
// 키 다름), 깊이(1 + nested[i] MaxNestingHeight() > MaxPrefabNestingDepth) CapacityExceeded·
// PrefabDepthExceeded와 Error 로그,
// ResolvePrefabResolveInput의 오류(노드 수 PrefabNodeLimit, 깊이·경로, 주소 겹침
// PrefabDuplicateNodeGuid 등 — 실패하면 Error 로그 한 줄 더), 할당 실패.
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>>
MakePrefabLayeredArchetype(Allocator& allocator, TypeRegistry& types, NamePool* names,
                           const SharedPtr<const PrefabArchetype>& base,
                           const PrefabOverrideSet& set,
                           Span<const SharedPtr<const PrefabArchetype>> nested,
                           Array<AssetLease>* leases, AssetDiagnostic* failure = nullptr) noexcept;

// 집합 펼치기 가상 뿌리 항목 id의 DeriveGuid 도메인이다(해석 입력 색인 열쇠로만 쓴다 — 결과 원형은
// 기준 표지를 지닌다, Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B6).
inline constexpr StringView PrefabExpandSetDomain = "Rocks.Prefab.Expand.v1";

// base(평범한 펼친 원형 — 구성은 base의 것) 위에 set 전부를 적용한 원형 하나다(Docs/Design/Prefab/
// 29-Pf8Cook.ko.md 16.37.3절 B6 — 레벨 배치 쿠커가 배치 집합을 편집기·쿠킹 원형 위에서 미리 펼쳐
// 본다). nested는 set의 NestedInstance 추가 노드 순서의 G 원형이다(base와 같은 구성의 평범한 원형,
// 에셋 = 그 노드 prefab — NestedInstance가 없으면 빈다, 16.37.3절 B9 5). "기준 base·overrides set인
// 가상 variant"(G는 캐시 원형 항목 — variant 게임 펼침과 같은 길)를 ResolvePrefabResolveInput으로
// 펼치므로 적용 규칙은 같은 구성의 spawn과 같다(Cooked면 고아·검토 항목 거부 —
// Docs/Design/Prefab 13.6.4절). 결과는 base의 (Asset, ResolvedRevision)을 지니고 VariantBase()는
// base 에셋이다. ResolveIssues()가 적용 진단이다. 결과를 캐시에 넣지 않는다. names는 base를 만든
// 공급과 같은 pool이어야 한다. 쿠킹 실행기 또는 Game 스레드에서 부른다(types를 쓰는 스레드).
//
// 사용 예(레벨 배치 쿠커):
//   auto checked = ExpandPrefabOverrideSet(allocator, types, names, cookedArchetype,
//                                          placement.overrides, cookedLayers.View(), &diagnostic);
//   if (!checked) { ... diagnostic.code ... }
//
// 오류(failure 진단 — asset은 base 에셋): base·names null·층 원형 base, nested가 NestedInstance와
// 수·에셋·구성이 맞지 않거나 층 원형, 같은 prefab의 두 원형 키 다름 InvalidArgument와 Error 로그,
// ResolvePrefabResolveInput의 오류(Cooked 적용의 거부 진단,
// 노드 수 PrefabNodeLimit 등 — 실패하면 Error 로그 한 줄 더), 할당 실패.
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>>
ExpandPrefabOverrideSet(Allocator& allocator, TypeRegistry& types, NamePool* names,
                        const SharedPtr<const PrefabArchetype>& base, const PrefabOverrideSet& set,
                        Span<const SharedPtr<const PrefabArchetype>> nested,
                        AssetDiagnostic* failure = nullptr) noexcept;

// set의 NestedInstance 추가 노드 목록(순서·NodeGuid·prefab·transform — transform은 성분이 정확히
// 같아야 한다)이 층 표 layered(층 원형 LayeredNested())와 같은지다(Docs/Design/Prefab 15.29.15절 —
// spawn·수집이 층 원형과 집합을 맞춘다). layered가 비면 set에 NestedInstance가 없어야 같다. 다르면
// reason(null 가능)에 로그용 영어 사유를 둔다(정적 문자열). 주소 표가 추가 노드 수보다 짧은 집합은
// 다르다고 본다. 어느 스레드에서나 부른다.
//
// 사용 예:
//   StringView reason;
//   if (!MatchPrefabLayeredNested(archetype.LayeredNested(), set, &reason)) { ... }
ROCKS_PREFAB_API bool MatchPrefabLayeredNested(Span<const PrefabLayeredNested> layered,
                                               const PrefabOverrideSet& set,
                                               StringView* reason = nullptr) noexcept;

// id의 해석된 원형이다(조회 길 — Game 스레드, Docs/Design/Prefab 15.26절). 공급 with(id) 안에서
// 구성 칸을 보고, 없으면 그 자리에서 GetPrefabArchetype(평범한 prefab — 키·캐시·복사·해석)이다.
// 있으면 with를 나온 뒤 CollectPrefabResolveInput → 뿌리가 캐시 원형이면 그것, 아니면
// ResolvePrefabResolveInput → 새로 해석한 원형 전부(안쪽 포함 — 안쪽도 따로 spawn한다)를 캐시에
// 넣는다. 펼치기 실패는 뿌리 (id, 뿌리 키)로 기억한다(할당 실패 말고 — 뿌리 키가 안쪽 키를 담으므로
// 안쪽을 고치면 풀린다). 안쪽 원형 넣기 실패는 Warning과 계속, 뿌리 넣기 실패는 조회 실패다. 해석
// 진단 Warning은 해석 한 번에 한 번이다(다음 조회는 캐시 적중). failure는 들어올 때 비운다.
//
// 사용 예(편집기 배치 공급):
//   auto archetype = GetPrefabArchetypeById(cache, MakeEditorPrefabResolveSources(source),
//                                           allocator, types, ClassDefaultsConfiguration::Editor,
//                                           asset, &diagnostic);
//
// 오류(failure 진단): sources.with null·id 빔 InvalidArgument, 공급 with의 오류,
// GetPrefabArchetype의 오류, CollectPrefabResolveInput의 오류(기억한 실패 포함),
// ResolvePrefabResolveInput의 오류, 뿌리 원형을 넣는 할당 실패.
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>>
GetPrefabArchetypeById(PrefabArchetypeCache& cache, const PrefabResolveSources& sources,
                       Allocator& allocator, TypeRegistry& types,
                       ClassDefaultsConfiguration configuration, AssetId id,
                       AssetDiagnostic* failure = nullptr) noexcept;

// id의 쿠킹 원형 키 cookedRevision을 센다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C5 6 —
// 쿠커와 레벨 쿠커가 같은 값을 얻는다): Cooked 구성으로 머리 걷기(CollectPrefabResolveInput 1단계만
// — 입력 복사·펼치기 없음)를 해 뿌리 걷기 키 W를 구하고 MakePrefabCookedRevision(W,
// flattenVersion)을 돌려준다. 원형 캐시를 쓰지 않는다(부를 때마다 임시 키 메모로 걷는다).
// flattenVersion은 시험만 바꾼다(기본 PrefabCookFlattenVersion). 공급 소유 스레드 전용이다.
// failure는 들어올 때 비운다.
//
// 사용 예(쿠커):
//   auto revision = ComputePrefabCookedRevision(sources, allocator, types, id, &diagnostic);
//
// 오류(failure 진단): sources.with null·id 빔 InvalidArgument, CollectPrefabResolveInput 1단계의
// 오류(공급 실패·순환·깊이·노드 추정·키 계산 — Error 로그 한 번), 할당 실패.
ROCKS_PREFAB_API Result<ContentHash>
ComputePrefabCookedRevision(const PrefabResolveSources& sources, Allocator& allocator,
                            TypeRegistry& types, AssetId id, AssetDiagnostic* failure = nullptr,
                            uint32 flattenVersion = PrefabCookFlattenVersion) noexcept;

// 게임 형태 공급이다(15.13절): with는 prefabs의 AssetManager에서 상주 lease를
// 얻어(AcquireResidentLease — 기준·중첩은 바깥의 Hard 의존이라 상주다) AssetManager::With 안에서
// visit를 부른다. memoRevisionsMayChange는 거짓이다. prefabs는 결과 공급보다 오래 산다.
//
// 사용 예:
//   const PrefabResolveSources sources = MakeResidentPrefabResolveSources(prefabs);
//
// with 오류: 편집기 형태(AssetManager 없음) Unsupported, 상주가 아님 NotReady(Error 로그
// PrefabPlacementNotResident와 같은 문구), 매니페스트에 없음 NotFound, 대표 객체가 PrefabAsset
// 아님 TypeMismatch, AcquireResidentLease·With의 오류, visit의 오류.
ROCKS_PREFAB_API PrefabResolveSources
MakeResidentPrefabResolveSources(PrefabWorld& prefabs) noexcept;

} // namespace rocks
