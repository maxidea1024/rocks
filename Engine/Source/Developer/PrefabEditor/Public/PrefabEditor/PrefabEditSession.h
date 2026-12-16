#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabEditing.h>

// 프리팹을 편집 World로 열기다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.7절 PF3d,
// 13-Pf6eEditor.ko.md 15.29.4·15.29.10절 PF6e2). 원형을 편집 World의 Level에 영속 Actor로
// 펼치고(PlacePrefabArchetype), 중첩 배치는 추적 인스턴스로 spawn하고, 저장(SavePrefab)이 물을
// NodeGuid를 기억하는 세션을 채운다 — 다시 저장해도 Actor·Component의 NodeGuid가 그대로다.
//
// 사용 예(편집기 — 프리팹 에셋 편집 열기·저장):
//   PrefabEditSession session(allocator);
//   PrefabEditOpenInput open;
//   open.set = &set;
//   open.placements = &placements;
//   open.asset = prefabId;
//   open.level = world.PersistentLevel();
//   if (auto opened = OpenPrefabAssetForEditing(open, session); !opened) { ... }
//   ... 편집(AddComponent 등) ...
//   auto saved = SavePrefab(allocator, set, lock, world, session.SaveInput(placements.Prefabs()),
//                           session.Asset());
//
// 스레드: 편집기 게임 스레드(World 소유 스레드) 전용이다.
namespace rocks {

// Apply 열기 입력이다(PrefabEditor/PrefabApplyLayers.h — 열기 입력은 포인터만 쥔다).
struct PrefabApplyLayers;

// 연 프리팹 하나의 편집 상태다: 연 Actor(원형 root 순서), 노드 대응표(handle → NodeGuid —
// Actor·선언 subobject가 아닌 노드만. Actor는 entityGuid, 선언 subobject는 소유 노드에서
// 파생되므로 저장이 묻지 않는다), 중첩 추적 인스턴스. 대응표에 없는 노드(편집 중 더한 Component)는
// 처음 물을 때 무작위 NodeGuid를 발급해 기억한다(같은 노드에 같은 값 — PrefabNodeGuids 계약).
//
// 수명: World·PrefabWorld와 묶이지 않는다(handle·id만 쥔다). 닫기는 호출자가 연 Actor와 중첩
// 인스턴스·variant 편집 인스턴스의 Actor를 파괴하고 세션을 버린다. Guids()가 돌려준 콜백은 세션을
// 가리키므로 세션보다 오래 쓰지 않는다.
class ROCKS_PREFABEDITOR_API PrefabEditSession {
public:
    explicit PrefabEditSession(Allocator& allocator) noexcept;
    PrefabEditSession(const PrefabEditSession&) = delete;
    PrefabEditSession& operator=(const PrefabEditSession&) = delete;

    // 연 프리팹의 AssetId다(열기 전·실패 뒤 0).
    AssetId Asset() const noexcept {
        return asset_;
    }

    // 연 Actor다(원형 root 순서 — 열 때 값으로 고정된다). 편집 중 Actor를 더하거나 지우지 않았으면
    // SavePrefab의 roots로 쓴다. 더하거나 지웠으면 저장할 때 Level의 영속 actors에서 다시 모은다
    // (PF3d 한계 — 세션은 Actor 목록 변경을 따라가지 않는다).
    Span<const ObjectHandle> Actors() const noexcept {
        return actors_.View();
    }

    // 연 중첩 추적 인스턴스다(PrefabAsset::nested 순서 — 열 때 값으로 고정된다). SavePrefab의
    // nested로 쓴다. 편집 중 중첩 배치를 더하거나 빼는 것은 따라가지 않는다(Docs/Design/Prefab
    // 15.29.10절). 인스턴스 아래 추가 중첩을 더하고 빼면(PrefabNestedEdit.h) 그 원소가 다시 spawn한
    // 새 id로 바뀐다.
    Span<const PrefabInstanceId> Nested() const noexcept {
        return nested_.View();
    }

    // variant를 열었으면 기준 원형을 펼친 추적 인스턴스(instanceGuid =
    // PrefabVariantEditGuid(Asset())) 이고, 아니면 무효다. variant 세션은 Actors()·Nested()가 빈다.
    // 추가 중첩을 더하고 빼면(PrefabNestedEdit.h) 다시 spawn한 새 id로 바뀐다.
    PrefabInstanceId Variant() const noexcept {
        return variant_;
    }

    // 주소 별칭이다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절): 열 때 저장물 aliases를
    // 복사하고 세션 풀기(PrefabEditor/PrefabUnpack.h UnpackPrefabSessionNested)가 끝에
    // 덧붙인다(정렬하지 않는다 — 저장이 정렬한 사본을 쓴다). SaveInput이 저장에 넘긴다.
    Span<const PrefabNodeAlias> Aliases() const noexcept {
        return aliases_.View();
    }

    // 접두 별칭이다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.12절): 열 때 저장물
    // pathAliases를 복사하고 세션 한 층 풀기가 끝에 덧붙인다(정렬하지 않는다). SaveInput이 저장에
    // 넘긴다.
    Span<const PrefabPathAlias> PathAliases() const noexcept {
        return pathAliases_.View();
    }

    // variant의 기준 prefab이다(variant가 아니면 0).
    AssetId Base() const noexcept {
        return base_;
    }

    // 마지막 열기가 클래스 기본값으로 둔 형이 바뀐 저장 필드 값 수다(Docs/Design/Prefab 16.41절
    // H2·H6 — 열기 정책이 SkipAndReport일 때만 0이 아닐 수 있다. variant 세션은 늘 0). 0이 아니면
    // SaveInput이 실어 SavePrefab이 저장을 거부한다(H8).
    uint32 RetypedFields() const noexcept {
        return retypedFields_;
    }

    // 이 세션의 저장 입력이다(15.29.10절): roots = Actors(), guids = Guids(), prefabs, nested =
    // Nested(), variant = Variant(), aliases = Aliases(), pathAliases = PathAliases(). inputs는
    // 빈다(세션에서 더한 최상위 Actor·명시 override는 호출자가 채운다). 돌려준 값은 세션과
    // prefabs를 가리키므로 그보다 오래 쓰지 않는다.
    //
    // 사용 예:
    //   auto saved = SavePrefab(allocator, set, lock, world, session.SaveInput(prefabs),
    //                           session.Asset());
    PrefabSaveInput SaveInput(PrefabWorld& prefabs) noexcept;

    // node의 NodeGuid다. 대응표에 없으면 무작위로 발급해 기억한다. 오류: node가 null
    // InvalidArgument, 발급·할당 실패.
    Result<Guid> NodeGuid(ObjectHandle node) noexcept;

    // SavePrefab에 넘길 NodeGuid 콜백이다(이 세션을 가리킨다).
    PrefabNodeGuids Guids() noexcept;

    // 지운 노드를 대응표에서 뺀다(없으면 아무것도 안 한다). undo할 수 있는 삭제에서는 부르지
    // 않는다(구조 복원이 같은 handle로 되살린다 — 지우면 undo 뒤 새 NodeGuid가 붙는다).
    void Forget(ObjectHandle node) noexcept;

    // 대응표 항목 수다.
    usize NodeCount() const noexcept {
        return nodes_.Count();
    }

    // 비운다(열기 전 상태).
    void Clear() noexcept;

private:
    // friend 선언이 첫 선언이라 export 속성을 같이 둔다(DLL 빌드의 재선언 속성 오류 방지).
    friend ROCKS_PREFABEDITOR_API Result<void>
    OpenPrefabForEditing(PrefabWorld&, const SharedPtr<const PrefabArchetype>&, ObjectHandle,
                         RetypedFieldPolicy, PrefabEditSession&, AssetDiagnostic*) noexcept;
    friend struct PrefabEditOpenAccess;
    // 추가 중첩 편집이 세션 인스턴스 id를 바꾼다(PrefabNestedEdit.h).
    friend struct PrefabNestedEditAccess;
    // 세션 중첩 풀기가 세션 자리·Actor·대응표·별칭을 바꾼다(PrefabUnpack.h).
    friend struct PrefabSessionUnpackAccess;

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept;

    AssetId asset_{};
    Array<ObjectHandle> actors_;
    HashMap<ObjectHandle, Guid> nodes_;
    Array<PrefabInstanceId> nested_;
    Array<PrefabNodeAlias> aliases_;
    Array<PrefabPathAlias> pathAliases_;
    PrefabInstanceId variant_;
    AssetId base_{};
    uint32 retypedFields_ = 0;
};

// archetype(편집기 구성으로 해석한 원형)을 편집 World의 level에 열고 out을 채운다(12.7절):
// out을 비우고 대응표·Actor 목록 용량을 먼저 확보한 뒤 PlacePrefabArchetype으로 펼치고, 선언
// subobject가 아니고 root가 아닌 노드(World 본문에서 root ⇔ Actor — 저장이 NodeGuid를 묻는
// 노드)의 handle → 원형 NodeGuid를 대응표에 넣고 Actor handle과 AssetId를 기억한다. 실패하면 out은
// 빈 채고 World에 아무것도 남지 않는다(할당은 편입 전에 끝낸다). failure는 들어올 때 비운다. 구성
// 칸 있는 prefab(펼친 원형)은 놓기가 거부한다 — OpenPrefabAssetForEditing으로 연다.
//
// retypedField는 본문의 형이 바뀐 저장 필드 정책이다(Docs/Design/Prefab 16.41절 H1·H6):
// Reject면 그런 필드로 놓기가 TypeMismatch로 실패하고, SkipAndReport면 값을 클래스 기본값으로 두고
// out.RetypedFields()에 센다. 이 함수는 패키지 집합이 없어 읽기 전용을 걸지 않는다 — 그 세션의
// SaveInput이 수를 실어 SavePrefab이 거부한다(H8).
//
// 오류: 용량 확보 실패 OutOfMemory, PlacePrefabArchetype의 오류(편집 World·편집기 구성 아님
// Unsupported, 펼친 원형 Unsupported, 같은 Entity ID가 이미 있음 AlreadyExists, Reject에서 형이
// 바뀐 필드 TypeMismatch 등).
ROCKS_PREFABEDITOR_API Result<void>
OpenPrefabForEditing(PrefabWorld& prefabs, const SharedPtr<const PrefabArchetype>& archetype,
                     ObjectHandle level, RetypedFieldPolicy retypedField, PrefabEditSession& out,
                     AssetDiagnostic* failure = nullptr) noexcept;

// 프리팹 에셋 편집 열기 입력이다(Docs/Design/Prefab 15.29.4·15.29.10절). 포인터는 열기가 돌아올
// 때까지 살아 있어야 한다.
struct PrefabEditOpenInput {
    // 프리팹 패키지를 여는 편집기 패키지 집합이다(열려 있지 않으면 연다).
    EditorPackageSet* set = nullptr;
    // 편집 World의 배치 서비스다(중첩 원형 공급과 추적 spawn — Prefabs()가 편집 World의
    // PrefabWorld).
    PrefabLevelPlacements* placements = nullptr;
    // 열 프리팹이다.
    AssetId asset{};
    // 열 Level이다(편집 World의 살아 있는 Level).
    ObjectHandle level;
    // 중첩·variant spawn·행 진단을 끝에 붙인다(null이면 종류·코드마다 Warning 로그). 열기가
    // 실패해도 그때까지 붙인 진단은 남는다(파괴 요청한 중첩의 spawn 진단 포함).
    Array<PrefabOverrideIssue>* issues = nullptr;
    // Apply to source 입력이다(Docs/Design/Prefab 16.29.12절 PF7c2b — SplitPrefabApplyLayers의
    // 결과). null이면 저장물 그대로 연다. 있으면 층 집합을 저장물 집합에 병합해 열고(variant V·중첩
    // O_i), 새 중첩 배치 층은 새 중첩으로 spawn하고, 본문 층 집합은 본문 놓기에 적용하며 교차
    // 고침을 행으로 쓴다.
    const PrefabApplyLayers* apply = nullptr;
    // 0이 아니면 새 variant 열기다(Docs/Design/Prefab/21-Pf7dMakeVariant.ko.md 16.30.1절 D4 — Make
    // variant): 저장물은 빈 구성이어야 하고(본문·중첩·교차 참조·base·overrides 없음), 이 prefab을
    // 기준으로 한 빈 variant로 연다. 그 뒤 세션 저장(SavePrefab variant 저장)이 asset에 기준과
    // overrides를 쓴다. asset 자신일 수 없다.
    AssetId variantBase{};
    // 자기 본문의 형이 바뀐 저장 필드 정책이다(Docs/Design/Prefab 16.41절 H1·H2). Reject(기본)면
    // 그런 필드로 열기가 TypeMismatch로 실패한다 — Apply to source·Make variant는 이 값을 쓴다.
    // 사용자 편집 열기만 SkipAndReport를 준다: 그 값을 클래스 기본값으로 두고, 수가 0보다 크면
    // 패키지를 읽기 전용(EditorPackageSet::MarkReadOnly)으로 두고 Warning 한 줄을 남긴다(수는
    // RetypedFields()). variant 기준·중첩 본문은 남의 본문이라 이 값과 무관하게 Reject다(H5).
    RetypedFieldPolicy retypedField = RetypedFieldPolicy::Reject;
};

// input.asset 프리팹을 편집 World에 열고 out을 채운다(15.29.10절): out을 비우고, 편집 World·편집기
// 구성인지 본 뒤 패키지를 열어 대표 PrefabAsset의 구성 모양을 보고(ValidatePrefabComposition
// Loaded) 해석 입력을 복사한 뒤, variant(base 있음)면 기준 원형을 placements.Archetypes()로 얻어 이
// prefab의 overrides로 추적 spawn하고(overrides에 추가 중첩이 있으면 그 층 원형으로 — 15.29.15절,
// instanceGuid = PrefabVariantEditGuid(asset), 원점·부착 없음,
// 지운 기준 노드를 가리키던 SoftEntityId는 비우고 진단 — 세션 Variant()·Base()) 끝낸다. 아니면 중첩
// 배치마다 SpawnPrefabPlacement(추적 — instanceGuid = 중첩 NodeGuid, 앵커 = 중첩 transform)하고,
// 본문이 있으면 구성 칸을 뺀 본문 원형을 해석해(캐시에 넣지 않는다) PlacePrefabArchetype으로 놓으며
// 본문 → 중첩 참조 행을 그 중첩 객체로 채운다(지운 대상은 null과 PrefabReferenceToRemovedNode
// 진단). 실패하면 이미 spawn한 중첩 인스턴스의 Actor를 파괴 요청하고 out을 비운다 — 파괴 대기
// Actor와 추적 항목은 안전 지점까지 남으므로 같은 World에서 다시 열기는 Settle 뒤다(그 전에는
// AlreadyExists). 열기가 연 패키지는 실패해도 집합에 열린 채 남는다(집합 소유 — 닫기는 호출자 몫).
// failure는 들어올 때 비운다.
//
// input.apply가 있으면(16.29.12절 PF7c2b) 어떤 spawn보다 먼저 입력 모양을 보고, 모든 병합(variant
// R = Merge(V, S_V) — 층 원형은 기준 위에 V·S_V 추가 중첩, 중첩 R_i = Merge(O_i, S_i))과 새 중첩
// 배치의 원형 공급, 본문 원형 해석, 본문 칸 검사, 행 목록(본문 집합이 덮는 저장 행을 거르고 교차
// 고침을 행으로)을 끝낸다. 그다음 저장 중첩(R_i), 새 중첩 배치(head 순 — Nested()에 더한다), 본문
// (본문 층 집합 적용 — 본문 byte가 없어도 집합이 Actor를 더하면 놓는다) 순으로 spawn한다.
//
// input.retypedField가 SkipAndReport면 자기 본문의 형이 바뀐 저장 필드 값을 클래스 기본값으로 두고,
// 수가 0보다 크면 패키지를 읽기 전용으로 두고 Warning 한 줄을 남긴다(16.41절 H2 — 다시 열기 전에
// 호출자가 set.Close(asset)로 닫아야 풀린다). 중첩·variant 기준 spawn이 실패하면 어느 prefab인지
// Error 한 줄을 남긴다(H5).
//
// 사용 예: 파일 머리 주석.
//
// 오류(failure 진단): set·placements null·asset 0·level null InvalidArgument, 편집 World·편집기
// 구성이 아님 Unsupported(Error 로그), 패키지 열기 오류, 대표 객체 없음·패키지 읽기 오류(Error
// 로그), 대표 객체가 PrefabAsset 아님 TypeMismatch(Error 로그), ValidatePrefabComposition의 오류,
// CopyPrefabArchetypeInput의 오류, variant 기준 원형 공급 오류(resolve 오류 그대로, null 원형·다른
// 에셋의 원형 InvalidArgument), 추가 중첩(NestedInstance)이 있는 variant·중첩의 층 원형 오류
// (MakePlacementLayeredArchetype — G prefab 공급·층 계약·깊이), variant spawn
// 오류(SpawnPrefab·SpawnPrefabArchetype — 같은 열쇠 AlreadyExists 등), SpawnPrefabPlacement의
// 오류(같은 열쇠의 추적 인스턴스 AlreadyExists 등), 본문 키·해석
// 오류(ComputePrefabResolvedRevision·
// ResolvePrefabArchetype), OpenPrefabForEditing·PlacePrefabArchetype의 오류(같은 Entity
// AlreadyExists, 행 대상 머리가 연 중첩이 아님 InvalidArgument 등), 할당 실패. apply가 있으면 더해:
// 입력 모양이 저장물과 다름(variant 표지·variant 층 수·교차 고침·층 머리 순서·없는 저장 중첩
// 머리·저장 중첩과 겹치는 새 배치·빈 prefab)·본문 층 원형 칸이 본문에 없거나 경로가 있음·교차 고침
// referrer가 범위 밖 InvalidArgument(Error 로그), 병합 오류(MergePrefabOverrideSets — 진단은
// issues), 층 원형·새 배치 공급 오류(MakePlacementLayeredArchetype·ResolvePrefabPlacement), 본문
// 집합 적용 오류(PlacePrefabArchetype). variantBase가 있으면 더해: variantBase가 asset이거나
// 저장물이 빈 구성이 아님 InvalidArgument(Error 로그 — 아무것도 spawn하기 전), 그 뒤는 variant
// 열기의 오류다.
ROCKS_PREFABEDITOR_API Result<void>
OpenPrefabAssetForEditing(const PrefabEditOpenInput& input, PrefabEditSession& out,
                          AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
