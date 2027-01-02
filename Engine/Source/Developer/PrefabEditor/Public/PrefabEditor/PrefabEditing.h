#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Prefab/PrefabBody.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <World/World.h>
#include <WorldBodyEditor/WorldBodyReferences.h>

// 편집기 프리팹 저장이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4절 PF2c,
// 13-Pf6eEditor.ko.md 15.29.3절 PF6e1). 편집 World의 최상위 Actor 몇 개(본문)와 추적 프리팹
// 인스턴스 몇 개(중첩)를 원형으로 프리팹 패키지에 쓴다.
//
// 사용 예(편집기 — 선택한 Actor로 프리팹 만들기):
//   auto created = set.Create(path, GeneratedType<PrefabAsset>::Id(), prefabId, &diagnostic);
//   PrefabSaveInput input;
//   input.roots = selection;
//   input.guids = guids;
//   auto saved = SavePrefab(allocator, set, lock, world, input, prefabId, &diagnostic);
//
// 스레드: 편집기 게임 스레드(World·EditorPackageSet 소유 스레드) 전용이다.
namespace rocks {

// 저장할 prefab의 원점이다(Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md 16.45.21절 M1). 레벨에 놓인
// Actor로 prefab을 만들 때 쓴다.
struct PrefabSaveSpace {
    // World의 이 점(cm)이 prefab의 원점이 된다. 회전과 크기는 그대로다.
    Vec3d pivot{0.0, 0.0, 0.0};
};

// 저장한 객체와 그 prefab 안 주소다. 놓은 인스턴스에서 같은 노드를 찾을 때 쓴다(FindPrefabNode).
struct PrefabSavedNode {
    explicit PrefabSavedNode(Allocator& allocator) noexcept : address(allocator) {
    }

    ObjectHandle object{};
    PrefabNodeAddress address;
};

// 저장 입력이다(15.29.3절). 모든 Span·포인터는 SavePrefab이 돌아올 때까지 살아 있어야 한다.
struct PrefabSaveInput {
    // 본문 Actor다(world의 최상위 Actor — 같은 Level). 중첩만 있는 prefab이면 빈다.
    Span<const ObjectHandle> roots{};
    // 본문의 Actor가 더한 Component의 NodeGuid 콜백이다(EncodePrefabBody).
    PrefabNodeGuids guids;
    // world의 PrefabWorld다(nested가 있으면 필수).
    PrefabWorld* prefabs = nullptr;
    // 본문에 둘 중첩 인스턴스다(prefabs의 추적 인스턴스 — 저장 순서는 instanceGuid 순, 중첩
    // NodeGuid = instanceGuid).
    Span<const PrefabInstanceId> nested{};
    // 유효하면 variant 저장이다(15.29.10절 PF6e2b): prefabs의 추적 인스턴스(instanceGuid =
    // PrefabVariantEditGuid(asset) — OpenPrefabAssetForEditing이 연 variant 편집 인스턴스)를
    // 수집해 overrides로, 그 원형 에셋을 base로 쓴다. roots·nested는 빈다. variant는 원점을 담지
    // 않는다 — 인스턴스 transform이 항등이 아니면 Warning 로그 뒤 그 이동은 저장하지 않는다.
    PrefabInstanceId variant;
    // 인스턴스마다 수집 입력을 채운다(편집 세션이 더한 최상위 Actor·NodeGuid 콜백·명시 override
    // — fill이 null이면 빈 입력: 새 추가 노드가 있으면 수집 오류).
    PrefabPlacementInputs inputs;
    // 주소 별칭이다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 — 세션이 연 저장물 별칭과 세션
    // 풀기가 더한 별칭, 순서 무관). 저장은 정렬한 사본을 쓰고 대상이 이번 본문에 없는 별칭은
    // 버린다(본문 없는 저장은 모두 버린다). 같은 from 주소 Entity 열쇠에 다른 대상, variant 저장의
    // 별칭은 InvalidArgument다.
    Span<const PrefabNodeAlias> aliases{};
    // 접두 별칭이다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.12절 — 세션이 연 저장물 접두
    // 별칭과 세션 한 층 풀기가 더한 별칭, 순서 무관). 저장은 정렬한 사본을 쓰고 to가 이번 중첩
    // 배치에 없는 별칭은 버린다. 형식 위반(from 길이·빈 Guid·빈 to), 같은 from에 다른 to, variant
    // 저장의 별칭은 InvalidArgument, MaxPrefabPathAliases를 넘으면 CapacityExceeded다.
    Span<const PrefabPathAlias> pathAliases{};
    // 이 입력을 만든 편집 세션이 클래스 기본값으로 읽은 형이 바뀐 저장 필드 값 수다(Docs/Design/
    // Prefab 16.41절 H8 — PrefabEditSession::SaveInput이 채운다). 0이 아니면 SavePrefab이 어느
    // asset에도 쓰지 않는다(기본값이 옛 값을 덮지 않게). 세션 SaveInput으로 만든 입력에만 걸린다 —
    // 세션 Actor로 입력을 직접 조립하는 호출자는 이 칸을 옮겨야 한다(레벨 쪽 채우기는 ScriptRuntime
    // 32.131절 c2-D11 후속).
    uint32 retypedFields = 0;
    // 있으면 본문과 중첩을 이 원점 기준의 자리로 저장한다. 묶음 밖의 부모에 붙은 본문 root는 World
    // 자리를 지킨 채 떼어 저장한다. 편집 World는 저장 앞뒤로 같다. 없으면 지금 상대 값을 그대로
    // 쓴다(prefab 편집 세션). variant 저장에는 줄 수 없다.
    Optional<PrefabSaveSpace> space;
    // null이 아니면 저장에 성공했을 때 저장한 객체와 주소로 채운다(비우고 시작한다). 본문 노드가
    // 앞이고 본문 순서다. 중첩 인스턴스의 노드는 그 뒤에 순서 없이 온다.
    Array<PrefabSavedNode>* savedNodes = nullptr;
};

// 본문만 있는 저장 입력이다(중첩·variant 없음 — 평범한 prefab 저장).
//
// 사용 예:
//   auto saved = SavePrefab(allocator, set, lock, world, MakePrefabBodySaveInput(roots, guids),
//                           prefabId);
inline PrefabSaveInput MakePrefabBodySaveInput(Span<const ObjectHandle> roots,
                                               const PrefabNodeGuids& guids = {}) noexcept {
    PrefabSaveInput input;
    input.roots = roots;
    input.guids = guids;
    return input;
}

// variant 편집 인스턴스 instanceGuid의 유도 도메인이다(15.29.10절).
inline constexpr StringView PrefabVariantEditDomain = "Rocks.Prefab.VariantEdit.v1";

// asset variant를 편집할 때 기준 원형을 펼친 추적 인스턴스의 instanceGuid다(DeriveGuid(
// PrefabVariantEditDomain, AssetId) — 결정적이라 다시 열어도 같은 Actor Entity다). 어느
// 스레드에서나 부른다.
//
// 사용 예:
//   const Guid instance = PrefabVariantEditGuid(prefabId);
ROCKS_PREFABEDITOR_API Guid PrefabVariantEditGuid(AssetId asset) noexcept;

// 저장 결과다.
struct PrefabSaveResult {
    // 본문 노드 수와 root 수다.
    uint32 objects = 0;
    uint32 roots = 0;
    // 중첩 인스턴스 수와 본문 → 중첩 참조 행 수다.
    uint32 nested = 0;
    uint32 crossReferences = 0;
    // 중첩 수집 진단 수다(Warning 로그 — 저장은 성공).
    uint32 issues = 0;
    // 색인에 없는 대상이라 의존 표에 넣지 않은 Soft 값 수다(경고 — 값은 그대로).
    uint32 missingReferences = 0;
    // 본문이 원형 자신을 가리키는 Soft 값을 가졌는지다(contentRevision을 표지로 바꿔 셌다).
    bool selfReference = false;
};

// 프리팹 본문의 의존 분류 규칙이다(11.4절): 자기 자신(asset)은 None이다. EditorOnly 쓰임만 있는
// 레벨 대상도 None이다(LevelMeshBatchActor::sourceLevel — prefab을 열 때 원본 레벨이 딸려 열리지
// 않게, 35-Pf9cMeshBatch 16.43.2절 MB1). Soft로 내리는 대표 타입은 없다: 다른 프리팹은 spawn
// 대상이고, 레벨 인스턴스의 레벨은 Hard라야 쿠킹 대상에 든다(WorldStreaming 3.10절 3).
ROCKS_PREFABEDITOR_API WorldBodyReferenceRules PrefabReferenceRules(AssetId asset) noexcept;

// input을 asset 프리팹 패키지에 원형으로 저장한다(asset이 열려 있지 않으면 연다 — 15.29.3절).
// lock은 쥔 에셋 DB 잠금이다. 순서: 색인·hook 표 → 패키지 열기 → 대표 타입 → 읽기 전용 → 안전
// 지점 → variant 수집(variant 저장 — 입력 모양을 보고 CapturePrefabPlacement로 overrides, 원형
// 에셋이 base) → 입력 모양 → Level 소속 → 중첩 수집(CapturePrefabPlacement — instanceGuid 순, 주소
// 번호 대응) → 중첩 root shear 검사 → 본문 인코딩(roots가 있을 때 — 수집 번호로 만든 중첩 대상 표를
// 넘겨 본문 → 중첩 참조를 crossReferences 행으로) → 노드 정보 자기 검사 → 모양
// 규칙(ValidatePrefabComposition Caller) → 순환·깊이·노드 수(CheckPrefabResolveChain — 저장할 새
// 칸으로) → 의존 분류(본문 Soft 쓰임 + 중첩 prefab·중첩 override의 추가 중첩 prefab은 Hard) →
// contentRevision v2(자기 참조는 PrefabSelfReference로 바꾼 본문) → bulk·칸 쓰기 → 저장. 칸 쓰기 전
// 실패는 패키지 객체를 바꾸지 않는다. 칸 쓰기 뒤 디스크 저장이 실패하면 메모리 객체는 새 값이고
// dirty로 남는다. roots가 비면 본문 칸(body·nodeInfo·표·objectCount)은 빈다. failure는 들어올 때
// 비우고, 진단 없는 실패도 failure.error에 담는다.
//
// 오류(처음 걸린 것, failure 진단): set에 색인·hook 표 없음·asset 0 InvalidArgument, 패키지 열기
// 오류, 대표 타입이 PrefabAsset이 아님 TypeMismatch·TypeMismatch, 읽기 전용 패키지
// Unsupported·NewerVersion, 안전 지점 밖(미룬 편집 효과·파괴 대기·Tick 안) Busy, variant 입력
// 모양(roots나 nested가 함께 있음·prefabs 없음·prefabs가 world의 것이 아님·부착 부모가 있음·
// instanceGuid가 PrefabVariantEditGuid(asset)가 아님 InvalidArgument·PrefabUnsaveableNode, 낡은 id
// StaleHandle, Name pool 다름 InvalidArgument — Error 로그), 입력 모양(roots·nested 모두 빔
// InvalidArgument, nested가 있는데 prefabs 없음·
// prefabs가 world의 것이 아님·nested id 중복·무효 id InvalidArgument·PrefabUnsaveableNode, 낡은 id
// StaleHandle, 부착 부모가 있는 중첩 InvalidArgument·PrefabUnsaveableNode, world와 패키지 집합의
// Name pool이 다름 InvalidArgument — Error 로그), 서로 다른 Level 소속 root·중첩
// InvalidArgument·PrefabUnsaveableNode(이 World의 Actor가 아닌 root는 인코딩 입력 검사가 그 코드로
// 거부한다), CapturePrefabPlacement의 오류(중첩 객체가 다른 객체를 가리킴 PrefabExternalReference
// 등), 중첩 root가 그 배치로 shear Unsupported·PrefabTransformShear, 본문 root가 중첩 인스턴스의
// 노드(원형 Actor·세션 추가 Actor) InvalidArgument·PrefabUnsaveableNode, EncodePrefabBody의
// 오류(행으로 담을 수 없는 본문 → 중첩 참조 PrefabExternalReference, 행 대상 깊이 초과
// PrefabDepthExceeded, 행 수 초과 PrefabCrossReferenceLimit 등), 본문·중첩·variant의 객체에 native
// 편집 데이터(지형, 칠한 식생)가 있음 Unsupported·PrefabUnsaveableNode(prefab 패키지는 그 데이터를
// 담지 않는다 — LevelPackage 7.3절), 노드 정보 자기 검사 실패,
// ValidatePrefabComposition의 오류, 순환 InvalidArgument·PrefabCycle, CheckPrefabResolveChain의 그
// 밖 오류(깊이·노드 수·없는 중첩), Required Soft 대상 없음 MissingDependency, 의존 패키지 열기
// 오류, 저장 오류, 할당 실패.
ROCKS_PREFABEDITOR_API Result<PrefabSaveResult>
SavePrefab(Allocator& allocator, EditorPackageSet& set, const AssetDatabaseLock& lock, World& world,
           const PrefabSaveInput& input, AssetId asset,
           AssetDiagnostic* failure = nullptr) noexcept;

// SavePrefab에서 마지막 디스크 저장만 뺀 것이다. 패키지의 칸과 본문까지 채우고 dirty로 둔다. 저장을
// 다른 곳이 맡을 때 쓴다(EditorAssetSession::CreateAsset의 init — 그 뒤 CreateAsset이 저장한다).
// 순서, 오류, 스레드는 SavePrefab과 같다.
//
// 사용 예:
//   auto written = WritePrefabPackage(allocator, args.packages, world, input, args.asset,
//                                     args.failure);
ROCKS_PREFABEDITOR_API Result<PrefabSaveResult>
WritePrefabPackage(Allocator& allocator, EditorPackageSet& set, World& world,
                   const PrefabSaveInput& input, AssetId asset,
                   AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
