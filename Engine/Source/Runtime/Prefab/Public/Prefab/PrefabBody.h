#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Result.h>
#include <Meta/PropertyPathSchema.h>
#include <Prefab/PrefabAsset.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabRevision.h>
#include <WorldBody/WorldBody.h>

// 프리팹 원형 본문 인코딩과 노드 정보 검증이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md
// 11.4절).
namespace rocks {

// contentRevision을 셀 때 본문의 자기 참조(원형 자신을 가리키는 Soft 값)를 바꿔 넣는 표지
// AssetId다(11.4절 — 복제가 자기 참조를 사본 id로 바꿔도 contentRevision이 그대로 맞다).
inline constexpr AssetId PrefabSelfReference{Guid{0x524f434b53505246ull, 0x53454c4652454631ull}};

// 선언 subobject 노드 NodeGuid의 파생 도메인이다(3.4절).
inline constexpr char PrefabSubobjectNodeDomain[] = "Rocks.Prefab.SubobjectNode.v1";

// Actor도 선언 subobject도 아닌 노드(Actor가 더한 Component)의 NodeGuid를 묻는 콜백이다(편집
// 세션이 기억한다 — Component에는 entity ID가 없다).
struct PrefabNodeGuids {
    // 그런 노드마다 부른다. 0이 아닌 Guid를 돌려준다(0이면 저장이 InvalidArgument·
    // PrefabDuplicateNodeGuid). 실패를 돌려주면 그 오류로 저장을 끝낸다. 결정적이어야 한다: 같은
    // 노드에는 몇 번 물어도 같은 Guid다(저장이 contentRevision을 셀 때 한 번 더 인코딩한다 — 다르면
    // ComputePrefabNormalizedRevision이 InvalidArgument).
    Result<Guid> (*nodeGuid)(ObjectHandle node, void* user) noexcept = nullptr;
    // 콜백에 그대로 넘긴다. EncodePrefabBody가 돌아올 때까지 살아 있어야 한다(쥐지 않는다).
    void* user = nullptr;
};

// 본문 밖이지만 저장할 수 있는 참조 대상(편집 World의 중첩 인스턴스 객체)의 표다(Docs/Design/
// Prefab/13-Pf6eEditor.ko.md 15.29.3절 4 — UE에는 없는 자리: 중첩 노드는 본문에 없다).
// EncodePrefabBody가 표에 있는 대상을 가리키는 본문 자리를 null로 쓰고 crossReferences 행을
// 만든다. 편집기 저장이 중첩 인스턴스 수집의 주소 번호 대응(PrefabCollectInput::numbers)으로
// 채운다. 소유 스레드 전용이고 인코딩 동안 바꾸지 않는다.
//
// 사용 예(편집기 저장 — 중첩 NodeGuid N의 수집 집합 주소 a를 표 주소 [N] + 경로로):
//   PrefabNestedTargets targets(allocator);
//   targets.AddObject(handle, path.View(), address.node);   // path = [N] + address.instancePath
//   targets.AddEntity(actorEntityGuid);                     // Actor면 entityGuid 필드 값
//   EncodePrefabBody(allocator, objects, types, access, roots, guids, out, &failure, {}, &targets);
class ROCKS_PREFAB_API PrefabNestedTargets {
public:
    explicit PrefabNestedTargets(Allocator& allocator) noexcept;
    PrefabNestedTargets(const PrefabNestedTargets&) = delete;
    PrefabNestedTargets& operator=(const PrefabNestedTargets&) = delete;

    // object의 펼친 원형 기준 주소(path 비지 않음 — 첫 원소 = 중첩 NodeGuid)를 둔다. 오류: null
    // object·빈 path·0 원소·0 node·이미 둔 object InvalidArgument, 할당 실패.
    Result<void> AddObject(ObjectHandle object, Span<const Guid> path, const Guid& node) noexcept;
    // 본문 SoftEntityId가 가리켜도 되는 중첩 Actor Entity(편집 World의 entityGuid 필드 값 — 주소
    // Entity를 중첩 instanceGuid로 파생한 값)를 둔다. 같은 값은 한 번만 남는다. 오류: 0
    // InvalidArgument, 할당 실패.
    Result<void> AddEntity(const Guid& entity) noexcept;
    // 이미 저장한 본문을 다시 인코딩할 때(복제 hook — 원본 본문을 임시 Registry에 되살린 것) 본문
    // 밖 SoftEntityId 검사를 건너뛴다(중첩 Entity는 저장 때 검사했다 — 임시 Registry에는 중첩
    // 인스턴스가 없다).
    void TrustSoftEntities() noexcept {
        trustSoftEntities_ = true;
    }

    // object의 주소다(없으면 null — 포인터는 다음 AddObject까지 유효하다).
    const PrefabNodeAddress* Find(ObjectHandle object) const noexcept;
    bool HasEntity(const Guid& entity) const noexcept;

    bool TrustsSoftEntities() const noexcept {
        return trustSoftEntities_;
    }

    bool IsEmpty() const noexcept {
        return addresses_.IsEmpty();
    }

    // 둔 객체 수다.
    usize Count() const noexcept {
        return addresses_.Size();
    }

    // 둔 객체마다 visit(object, address)를 부른다. 순서는 정해져 있지 않다.
    //
    // 사용 예:
    //   targets.ForEach([&](ObjectHandle object, const PrefabNodeAddress& address) noexcept { ...
    //   });
    template <class Visitor>
    void ForEach(Visitor&& visit) const noexcept {
        objects_.ForEach([&](const ObjectHandle& object, uint32 index) noexcept {
            visit(object, addresses_[index]);
        });
    }

private:
    Allocator& allocator_;
    HashMap<ObjectHandle, uint32> objects_;
    Array<PrefabNodeAddress> addresses_;
    HashSet<Guid> entities_;
    bool trustSoftEntities_ = false;
};

// EncodePrefabBody의 결과다.
struct PrefabBodyEncodeResult {
    explicit PrefabBodyEncodeResult(Allocator& allocator) noexcept
        : bytes(allocator), nodeInfo(allocator), description(allocator), softUses(allocator),
          classUses(allocator), crossReferences(allocator), nodes(allocator) {
    }

    // graph v2 Editor 본문(NodeTable 있음, BaseOuter 없음, 외부 참조 0)이다. 여러 그래프 원형의
    // 그래프 본문은 다른 그래프 노드를 import로 가리키며 이 결과가 아니라 PrefabArchetypeGraph다
    // (Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E3·E4).
    Array<uint8> bytes;
    // 본문 노드 순서의 노드 정보다.
    Array<PrefabNodeInfo> nodeInfo;
    // 본문 타입 표·노드 수다(DescribeWorldBody와 같다).
    WorldBodyDescription description;
    // 본문 Soft 값과 쓰임 표지다(EncodeWorldBody와 같다).
    Array<WorldBodySoftUse> softUses;
    // 본문 값이 고른 클래스다(TypeId 순·중복 없음 — EncodeWorldBody와 같다).
    Array<TypeId> classUses;
    // 본문 → 중첩 참조 행이다((referrer, path) 순 — 중첩 대상 표가 있을 때만 생긴다).
    Array<PrefabCrossReference> crossReferences;
    // nodeInfo와 같은 순서의 인코딩한 객체다(EncodePrefabBody만 채운다).
    Array<ObjectHandle> nodes;
};

// 선언 subobject 노드의 NodeGuid다: DeriveGuid(PrefabSubobjectNodeDomain, 소유 노드 NodeGuid,
// SubobjectGuid). 어느 스레드에서나 부른다.
ROCKS_PREFAB_API Guid PrefabSubobjectNodeGuid(const Guid& owner, const Guid& subobject) noexcept;

// roots(편집 World 최상위 Actor)에서 Editor 본문을 인코딩한다(11.4절). 노드 집합: roots를 NodeGuid
// (= entityGuid) 순으로 정렬하고 root마다 그 자신과 CollectInners(DepthFirst) 결과를 붙인다(Actor가
// 소유한 것은 모두 원형이다 — 필드가 가리키지 않는 Inner 포함). 집합 밖 참조(강한·weak·이벤트
// 바인딩의 살아 있는 대상)와 집합 밖 entity를 가리키는 SoftEntityId 값은 원형 밖 World 참조라
// 거부한다(조용히 null로 쓰지 않는다 — 이미 죽은 weak·바인딩 대상은 graph 계약대로 null이다).
// NodeGuid: 선언 subobject 노드는 파생 식, Actor 노드(root와 그 밖)는 entityGuid, 그 밖은 콜백이다.
// 소유 스레드 전용이다. 같은 값이면 같은 byte다(roots 순서와 무관 — 입력 검사도 범주마다 roots
// 전체를 본다). failure는 들어올 때 비우고, 실패하면 진단 없는 오류도 failure.error에 담는다.
// 실패하면 out은 빈다.
//
// 사용 예(편집기 저장 — SavePrefab):
//   PrefabBodyEncodeResult encoded(allocator);
//   auto done = EncodePrefabBody(allocator, world.Objects(), types, world.Access(), roots,
//                                guids, encoded, failure);
//
// 오류(처음 걸린 범주, failure 진단 — handle 검사는 null → 다른 Registry → stale·접근 오류 순):
// roots가 비었거나 null 원소 InvalidArgument, 다른 Registry의 handle WrongContext, stale 원소
// InvalidArgument, 접근 오류(Busy·ShuttingDown 등) 그 코드, roots 수가
// MaxPrefabNodes 초과 CapacityExceeded·PrefabNodeLimit, 중복 InvalidArgument(PrefabNodeLimit 말고는
// 진단 없음), Actor가 아님
// TypeMismatch·PrefabUnsaveableNode, Outer가 있음 InvalidArgument·PrefabUnsaveableNode, Actor
// entityGuid 0·root끼리 같은 entityGuid InvalidArgument·PrefabDuplicateNodeGuid, 노드 수가
// MaxPrefabNodes 초과 CapacityExceeded·PrefabNodeLimit(graph 저장 전), 저장할 수 없는
// 노드(Transient·Deprecated 클래스, Level 파생) Unsupported·PrefabUnsaveableNode, 집합 밖 참조
// InvalidArgument· PrefabExternalReference(대상 타입은 로그), 그 밖의 graph 저장 오류(다른 한도
// CapacityExceeded — 진단 없음, Required InvalidArgument), 집합 밖 entity의 SoftEntityId
// InvalidArgument· PrefabExternalReference, 콜백 없는데 콜백이 필요한 노드 InvalidArgument, 콜백
// 실패 그 오류, 본문 NodeTable이 집합과 어긋남(내부 오류 — 진단 없음: 노드 수가 다름
// InvalidArgument, 소유 노드 번호가 범위 밖 CorruptData), NodeGuid
// 0·중복 InvalidArgument·PrefabDuplicateNodeGuid, 할당 실패.
//
// rewrite: 본문 Soft 값의 AssetId 바꾸기다(복제 — 원본 자신을 사본 id로, contentRevision — 자기
// 자신을 PrefabSelfReference로). softUses는 바꾼 뒤 값이다(Core
// FieldEncodeContext가 치환한 id로 수집한다).
//
// nested: 중첩 대상 표다(null이면 집합 밖 참조는 모두 거부 — 15.29.3절 4). 표에 있는 대상을
// 가리키는 자리는 null로 쓰고 out.crossReferences 행((referrer, path) 순)이 된다. 본문 SoftEntityId
// 허용 집합에 표의 Entity를 더한다(TrustSoftEntities면 그 검사를 건너뛴다). 표가 있을 때 더 붙는
// 오류(failure 진단, Error 로그에 노드 번호·맨 위 필드·까닭): Required 자리·Map·Set 항목 자리·
// attachParent·행으로 다시 쓸 수 없는 자리(풀리지 않음·Transient·강한 단일·ObjectRefArray 원소·
// weak가 아님·되읽기 다름) InvalidArgument·PrefabExternalReference, 대상 경로 길이가
// MaxPrefabNestingDepth 초과 CapacityExceeded·PrefabDepthExceeded, 행 수가 MaxPrefabCrossReferences
// 초과 CapacityExceeded·PrefabCrossReferenceLimit.
//
// packStructArrays: WorldBodyEncodeOptions::packStructArrays다. 저장된 본문과 견주거나 그 본문을
// 제자리에서 고칠 때(문구 재발급)만 끈다(그 밖의 새 본문은 늘 켠다).
ROCKS_PREFAB_API Result<void> EncodePrefabBody(
    Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
    const ObjectAccessContext& access, Span<const ObjectHandle> roots, const PrefabNodeGuids& guids,
    PrefabBodyEncodeResult& out, AssetDiagnostic* failure = nullptr, WorldBodyRewrite rewrite = {},
    const PrefabNestedTargets* nested = nullptr, bool packStructArrays = true) noexcept;

// ComputePrefabNormalizedRevision의 결과다.
struct PrefabNormalizedRevision {
    ContentHash contentRevision{};
    // 본문 Soft 값 가운데 self를 가리키는 것이 있었는지다(없으면 contentRevision은 그대로
    // 인코딩한 본문의 해시와 같다).
    bool selfReference = false;
};

// roots 본문의 contentRevision이다(11.4절 정규화 — 저장과 복제가 함께 쓴다): self를 가리키는
// Soft 값을 PrefabSelfReference로 바꿔 EncodePrefabBody로 인코딩하고, 그 byte와 nodeInfo와
// composition(variant·중첩 칸 — Docs/Design/Prefab 15.12절 v2)을 ComputePrefabContentRevision으로
// 센다(composition의 Name은 objects.Names()로 읽는다 — 집합의 Name이 발급된 pool이어야 한다).
// expectedNodeInfo가 비어 있지 않으면 인코딩한 nodeInfo가 그와 같아야 한다(저장 — 처음 인코딩의
// 노드 정보, 복제 — 원본 노드 정보). 소유 스레드 전용이다. failure는 들어올 때 비운다.
//
// 사용 예(복제 — 원본 본문이 지금 코드로 같은 byte가 되는지 확인):
//   auto normalized = ComputePrefabNormalizedRevision(allocator, registry, types, access, roots,
//                                                     guids, original, info.View(),
//                                                     MakePrefabCompositionView(asset),
//                                                     &diagnostic);
//   if (normalized && !(normalized.Value().contentRevision == asset.contentRevision)) { ... }
//
// 오류(failure 진단): EncodePrefabBody의 오류, 노드 정보가 expectedNodeInfo와 다름
// InvalidArgument·PrefabDuplicateNodeGuid(콜백이 결정적이지 않다 — Error 로그), composition이
// 비지 않았는데 objects에 Name pool이 없음 InvalidArgument, Name 읽기 오류(HashPrefabOverrideSet),
// 할당 실패.
//
// nested: EncodePrefabBody에 그대로 넘긴다(저장 — 처음 인코딩과 같은 표, 복제 — TrustSoftEntities
// 표). 인코딩한 행은 버린다(revision은 composition의 crossReferences로 센다).
//
// duplicate: 복제 hook이 사본 revision을 셀 때 본문 인코딩과 같은 바꾸기를 넘긴다(본문 Soft
// 값이 묶음의 다른 사본을 가리키거나 본문 Text id를 사본 id로 바꿔도 사본을 열어 다시 센 값과
// 같게 — 저장은 빈 값). duplicate.table은 묶음 복제의 Soft 다시 쓰기 표(from 오름차순 —
// PackageAssetRemap 계약, Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G8)다. 비면 본문
// Soft 값 중 self만 PrefabSelfReference로 바꾼다. 있으면 그 표를 따르되 from == self 행은
// PrefabSelfReference로 바꾼다(self가 표에 없으면 그 행을 더한다). duplicate.textCopy와
// duplicate.textIds는 인코딩에 그대로 넘긴다(16.34.2절 D10 — 에셋 문구 id를 사본 id에서 파생,
// 제자리 재발급은 textCopy가 self이고 textIds가 고른 옛 id — Localization 07.03 LZ5c3e2b1b2).
//
// packStructArrays: 저장된 contentRevision과 견줄 때 저장된 본문이 묶음 전 형식이면 끈다(Docs/
// Design/PackedStructArray.ko.md 6.2절 — PrefabBodyPacksArrays가 답한다). 그 형식 그대로 제자리에서
// 고치는 본문의 새 revision도 같다. 그 밖에는 늘 켠다.
ROCKS_PREFAB_API Result<PrefabNormalizedRevision> ComputePrefabNormalizedRevision(
    Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
    const ObjectAccessContext& access, Span<const ObjectHandle> roots, const PrefabNodeGuids& guids,
    AssetId self, Span<const PrefabNodeInfo> expectedNodeInfo,
    const PrefabCompositionView& composition, AssetDiagnostic* failure = nullptr,
    const PrefabNestedTargets* nested = nullptr, WorldBodyRewrite duplicate = {},
    bool packStructArrays = true) noexcept;

// 저장된 본문 body를 같은 byte로 다시 인코딩하려면 숫자 struct 배열을 묶어야 하는지다(그래프
// 형식 버전이 PackedObjectGraphFormatVersion 이상). 거짓이면 묶음 전에 저장했거나 묶을 배열이
// 없는 본문이고, 어느 쪽이든 묶지 않으면 같은 byte다. 어느 스레드에서나 부른다.
//
// 사용 예(복제가 원본 revision을 확인할 때):
//   auto packs = PrefabBodyPacksArrays(body);
//   if (!packs) { return Result<void>::Failure(packs.Error()); }
//   auto normalized = ComputePrefabNormalizedRevision(..., nestedTargets, {}, packs.Value());
//
// 오류: ReadGraphFormatVersion의 오류.
ROCKS_PREFAB_API Result<bool> PrefabBodyPacksArrays(Span<const uint8> body) noexcept;

// nodeInfo가 body NodeTable과 맞는지 본다(registry 없이 — ReadGraphNodeTable). 종류 0 노드의
// NodeGuid는 registry 없이 대조할 수 없다(Actor 행을 맞바꿔도 통과 — 본문 Actor entityGuid 대조는
// PF2d 해석이 Commit 뒤에 한다). 어느 스레드에서나 부른다. failure는 들어올 때 비운다.
//
// 사용 예(해석 2단계 — PF2d):
//   if (auto checked = ValidatePrefabNodeInfo(allocator, body, nodeInfo, &diagnostic); !checked) {
//       return checked;
//   }
//
// 오류(failure 진단, 대조 순서대로): NodeTable 읽기 오류(ReadGraphNodeTable — 형식 Unsupported·
// 한도 CapacityExceeded 포함 그 코드)·PrefabNodeTableMismatch,
// 길이가 다름, 종류 1 노드인데 kind ≠ ClassSubobject·subobject가 항목과 다름·NodeGuid가 파생 식과
// 다름, 종류 0인데 kind ≠ Object·subobject ≠ 0이면 CorruptData·PrefabNodeTableMismatch, NodeGuid
// 0·중복 CorruptData·PrefabDuplicateNodeGuid(소유 노드 NodeGuid가 0이면 subobject 노드의 파생
// 대조가 먼저라 PrefabNodeTableMismatch), 할당 실패.
//
// scope가 Address면(쿠킹 펼친 본문 — Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C1) 같은
// 프리팹을 두 번 중첩한 노드가 NodeGuid를 함께 쓰므로 중복은 보지 않고 0만 거부한다(주소 = (경로,
// NodeGuid) 겹침은 원형 마무리가 경로 행으로 본다).
enum class PrefabNodeGuidScope : uint8 {
    // 본문 안 NodeGuid가 모두 다르다(편집기 원형 — 저장 본문).
    Body,
    // 경로마다 다르다(쿠킹 원형 — 경로 행 없이는 판정하지 않는다).
    Address
};

ROCKS_PREFAB_API Result<void>
ValidatePrefabNodeInfo(Allocator& allocator, Span<const uint8> body,
                       Span<const PrefabNodeInfo> nodeInfo, AssetDiagnostic* failure = nullptr,
                       PrefabNodeGuidScope scope = PrefabNodeGuidScope::Body) noexcept;

// owner(살아 있는 객체)의 path 자리가 본문 → 중첩 참조 행(PrefabCrossReference)으로 담을 수 있는
// 자리인지다(Docs/Design/Prefab 15.24절 — EncodePrefabBody의 행 만들기와 같은 자리 판정, 값 읽기
// 대조는 빼고). 거짓인 경우: 빈 경로·MaxPropertyPathSteps 초과, 맨 위 필드가 SceneComponent
// attachParent, 경로가 owner 스키마로 풀리지 않음, Transient·Required 필드를 지남, 중간 단계가
// struct 멤버·struct Array 원소가 아니거나 끝이 강한 단일·ObjectRefArray 원소·weak(단일·Array
// 원소)가 아님, 끝 자리의 weak 여부가 weak와 다름. path는 필드·Index 단계만 받는다(Key 등은 거짓).
// Apply 준비가 본문 층 항목의 중첩 노드 참조를 분류할 때 쓴다(Docs/Design/Prefab/18-Pf7c1Plan.ko.md
// 16.29.10절). 소유 스레드 전용이다.
//
// 사용 예:
//   auto rowable = IsPrefabCrossReferenceSlot(registry, access, node, slot.path, slot.weak);
//   if (rowable && !rowable.Value()) { /* CrossLayer */ }
//
// 오류: 할당 실패(그 밖의 풀기 실패는 거짓).
ROCKS_PREFAB_API Result<bool>
IsPrefabCrossReferenceSlot(ObjectRegistry& objects, const ObjectAccessContext& access,
                           ObjectHandle owner, Span<const PathStep> path, bool weak) noexcept;

} // namespace rocks
