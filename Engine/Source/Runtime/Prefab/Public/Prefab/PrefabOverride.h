#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/PackageAssetRemap.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Meta/TypeSchema.h>
#include <Object/SoftObjectRef.h>
#include <ObjectSerialization/ObjectRecord.h>

// 프리팹 인스턴스 override 집합 형식이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.3절 PF4c — UE
// 인스턴스 property override·추가·삭제 컴포넌트 대응). 원형과 다른 값(단위 경로 + 값), Map·Set key
// 하나, 추가 노드, 삭제한 원형 노드, 값·key 항목 대상 노드 타입의 저장 버전을 담는다. 노드는 주소
// 번호(1부터)로 가리킨다: 1..archetypeNodes는 수집 때 원형 노드(그 NodeGuid), 그 뒤는 추가 노드다.
// payload 안 참조도 주소 번호(U32, 0 = null)라 원형 본문 Record와 byte로 비교된다(13.2절 P4-D2).
// PF5 배치(PrefabPlacement)·PF6
// variant(PrefabAsset.overrides)·중첩(PrefabAsset.nested[i].overrides)이 이 struct를 필드로 쓴다.
// 중첩 노드는 주소의 instancePath(중첩 인스턴스 NodeGuid 사슬 — 15.3절)로 가리킨다.
//
// 스레드: 값 형식이다(검증은 어느 스레드에서나 — 입력만 읽는다).
namespace rocks {

class PrefabAsset;

// 노드 주소다(NodeGuid — 원형 노드면 원형의 노드 정보 NodeGuid, 추가 노드면 수집이 정한 NodeGuid).
// 중첩 노드는 instancePath(바깥부터 중첩 인스턴스 NodeGuid 사슬)와 그 중첩 prefab 안 NodeGuid로
// 가리킨다. 주소 중복 판정은 (instancePath, node) 쌍이다.
ROCKS_STRUCT()
struct PrefabNodeAddress {
    ROCKS_GENERATED_BODY()

    explicit PrefabNodeAddress(Allocator& allocator) noexcept : instancePath(allocator) {
    }

    // 중첩 인스턴스 경로다(Docs/Design/Prefab 15.3절): 원형 노드 주소는 0..MaxPrefabNestingDepth
    // 원소(0 없음), 추가 노드 주소는 빈 경로(추가 노드는 그 집합의 층에 속한다).
    ROCKS_PROPERTY() Array<Guid> instancePath;
    ROCKS_PROPERTY() Guid node;
};

// 값 override 하나다: 노드 하나의 단위 경로(필드 ID 사슬)와 그 단위 값이다.
ROCKS_STRUCT()
struct PrefabValueOverride {
    ROCKS_GENERATED_BODY()

    explicit PrefabValueOverride(Allocator& allocator) noexcept
        : path(allocator), payload(allocator) {
    }

    // 주소 번호다(1부터).
    ROCKS_PROPERTY() uint32 address = 0;
    // 단위 경로다(필드 ID 사슬 — 비지 않는다).
    ROCKS_PROPERTY() Array<Guid> path;
    // 단위 값의 WireType이다.
    ROCKS_PROPERTY() uint32 wireType = 0;
    // 단위 값이다(참조 = 주소 번호 U32, 0 = null). MaxElements는 MaxPrefabOverrideValueBytes와
    // 같다.
    ROCKS_PROPERTY(MaxElements = 1048576) Array<uint8> payload;
};

// Map·Set key override 하나다: Set 원소 하나 또는 단일 값 Map 항목 하나(13.2절 P4-D8).
ROCKS_STRUCT()
struct PrefabKeyOverride {
    ROCKS_GENERATED_BODY()

    explicit PrefabKeyOverride(Allocator& allocator) noexcept
        : path(allocator), key(allocator), value(allocator) {
    }

    ROCKS_PROPERTY() uint32 address = 0;
    // Set·단일 값 Map 필드까지의 필드 ID 사슬이다.
    ROCKS_PROPERTY() Array<Guid> path;
    // key의 값 종류(ValueKind — Map 키 종류)이고 key는 그 PathKey 정규형 byte다(Object/PathKey.h).
    ROCKS_PROPERTY() uint32 keyKind = 0;
    ROCKS_PROPERTY(MaxElements = 1048576) Array<uint8> key;
    // 참이면 key를 지운다(값 칸은 빈다).
    ROCKS_PROPERTY() bool removed = false;
    // Map 값의 WireType과 payload다(Set·removed는 0·빈 값).
    ROCKS_PROPERTY() uint32 valueWireType = 0;
    ROCKS_PROPERTY(MaxElements = 1048576) Array<uint8> value;
};

// 추가 노드의 종류다.
ROCKS_ENUM()
enum class PrefabAddedNodeKind : uint8 {
    // 새로 만드는 객체(Actor·Component)다.
    Object = 0,
    // 추가 Object 노드가 instancing으로 만든 선언 subobject다(묶기만 한다 — graph 노드 종류 1과
    // 같다).
    DeclaredSubobject = 1,
    // 추가 중첩 인스턴스다(Docs/Design/Prefab 15.3절 — prefab·transform만 쓴다). prefab 에셋의
    // 집합(variant overrides·nested[i].overrides)에만 있을 수 있다(spawn·레벨 배치 집합은 spawn이
    // Unsupported로 거부한다 — P6-D8). 그 안 노드는 같은 집합의 원형 노드 주소처럼 경로
    // [이 추가 노드 NodeGuid, ...]로 가리킨다.
    NestedInstance = 2
};

// 추가 노드 하나다(addresses[archetypeNodes + i]의 노드).
ROCKS_STRUCT()
struct PrefabAddedNode {
    ROCKS_GENERATED_BODY()

    explicit PrefabAddedNode(Allocator& allocator) noexcept : record(allocator), prefab(allocator) {
    }

    ROCKS_PROPERTY() PrefabAddedNodeKind kind = PrefabAddedNodeKind::Object;
    // Outer 주소 번호다(최상위 추가 Actor는 0, 선언 subobject는 소유 추가 노드).
    ROCKS_PROPERTY() uint32 parent = 0;
    // 선언 subobject의 SubobjectGuid다(Object는 0).
    ROCKS_PROPERTY() Guid subobject;
    // Object의 타입이다(선언 subobject는 소유 클래스가 정한다 — 0).
    ROCKS_PROPERTY() Guid type;
    // Object Component의 이름이다(Actor·선언 subobject는 None).
    ROCKS_PROPERTY() Name name;
    // record의 스키마 버전이다.
    ROCKS_PROPERTY() uint32 schemaVersion = 0;
    // 저장 Record 전부다(참조 = 주소 번호, 소유 목록 필드 없음).
    ROCKS_PROPERTY(MaxElements = 1048576) Array<uint8> record;
    // NestedInstance의 중첩 prefab이다(비지 않는다 — Object·DeclaredSubobject는 null).
    ROCKS_PROPERTY() SoftObjectRef<PrefabAsset> prefab;
    // NestedInstance의 원점이다(그 집합 층의 prefab 공간 — Object·DeclaredSubobject는 기본값).
    ROCKS_PROPERTY() Transform transform;
};

// 값·key 항목 대상 노드 타입의 저장 스키마 버전이다(다르면 그 노드 항목은 검토 — P4-D4).
ROCKS_STRUCT()
struct PrefabTypeVersion {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Guid type;
    ROCKS_PROPERTY() uint32 version = 0;
};

// 인스턴스 하나의 override 집합이다. 정렬(결정성 — 같은 인스턴스 상태면 같은 byte): values·keys는
// (주소, 사슬 사전 순 — Guid는 high·low 순, key는 (keyKind, key byte 사전 순)), removed는 오름차순,
// typeVersions는 TypeId 순, added는 수집 순이다. MaxElements는 PrefabLimits.h 한도와 같다
// (PrefabOverrideSet_LimitExceeded가 대조한다).
ROCKS_STRUCT()
struct PrefabOverrideSet {
    ROCKS_GENERATED_BODY()

    explicit PrefabOverrideSet(Allocator& allocator) noexcept
        : addresses(allocator), values(allocator), keys(allocator), added(allocator),
          removed(allocator), typeVersions(allocator) {
    }

    // 원형 노드(수집 때 순서) + 추가 노드다.
    ROCKS_PROPERTY(MaxElements = 65536) Array<PrefabNodeAddress> addresses;
    // addresses 앞부분의 원형 노드 수다.
    ROCKS_PROPERTY() uint32 archetypeNodes = 0;
    ROCKS_PROPERTY(MaxElements = 65536) Array<PrefabValueOverride> values;
    ROCKS_PROPERTY(MaxElements = 65536) Array<PrefabKeyOverride> keys;
    ROCKS_PROPERTY(MaxElements = 65536) Array<PrefabAddedNode> added;
    // 삭제한 원형 노드 주소 번호다.
    ROCKS_PROPERTY(MaxElements = 65536) Array<uint32> removed;
    ROCKS_PROPERTY(MaxElements = 65536) Array<PrefabTypeVersion> typeVersions;
};

// spawn이 원형 값을 쓰지 않는 필드 플래그다(복제 제외 — Prefab 3.3절 7항). 그 필드는 override
// 단위가 아니다(P4-D10 — 적용은 거부, 수집은 건너뛴다).
inline constexpr uint32 PrefabSpawnSkippedFlags =
    static_cast<uint32>(FieldFlags::DuplicateTransient) |
    static_cast<uint32>(FieldFlags::NonTryoutDuplicateTransient);

// key 단위 Map의 값 종류인지다(13.6.1절 — Registry 없이 wire에서 단일 값을 만들 수 있는 Bool·정수
// 8종·Enum·Float32·Float64·Guid·AssetId·Utf8String). 어느 스레드에서나 부른다.
ROCKS_PREFAB_API bool IsPrefabKeyedMapValueKind(ValueKind kind) noexcept;

// field가 key 단위 필드인지다(P4-D8 — Set, 또는 값 종류가 IsPrefabKeyedMapValueKind인 Map). Map
// 키·Set 원소는 스키마 규칙상 강한·weak 참조가 될 수 없으므로 key는 늘 PathKey 정규형이다. 그 밖의
// Set·Map(값 struct Map·ObjectRefMap)은 필드 통째 값 항목이다. 어느 스레드에서나 부른다.
//
// 사용 예:
//   if (IsPrefabKeyField(field)) { /* key 항목으로 기록 */ }
ROCKS_PREFAB_API bool IsPrefabKeyField(const FieldSchema& field) noexcept;

// set의 일곱 칸(주소·원형 노드 수·값·key·추가·지우기·타입 버전)이 모두 비었는지다(기준 없는
// prefab의 overrides 판정). 어느 스레드에서나 부른다.
//
// 사용 예:
//   if (!IsEmptyPrefabOverrideSet(asset.overrides)) { /* variant 또는 형식 위반 */ }
ROCKS_PREFAB_API bool IsEmptyPrefabOverrideSet(const PrefabOverrideSet& set) noexcept;

// 검증할 집합의 출처다(오류 코드를 고른다).
enum class PrefabOverrideSource : uint8 {
    // 호출자가 만든 집합(spawn 인자·수집 결과) — 형식 위반은 InvalidArgument다.
    Caller,
    // 패키지에서 읽은 집합 — 형식 위반은 CorruptData·CorruptPackage다.
    Loaded
};

// 집합의 형식 규칙을 본다(13.3절 — spawn 전·로드 뒤). 원형·타입 등록은 보지 않는다(주소 대응·
// payload 안 참조 번호·경로 해석은 spawn이 본다 — 13.6절). 어느 스레드에서나 부른다(set만
// 읽는다). allocator는 NodeGuid 중복 검사의 임시 버퍼다. failure는 들어올 때 비운다.
//
// 규칙(검사 순서): 한도(항목 합 = values + keys + added + removed가 MaxPrefabOverrides 이하,
// 주소 수 MaxPrefabOverrideAddresses 이하, typeVersions 수 MaxPrefabOverrides 이하,
// payload·key·value·record 하나 MaxPrefabOverrideValueBytes 이하, 내용 byte 합
// MaxPrefabOverrideSetBytes 이하) → 주소(archetypeNodes ≤ 주소 수, added 수 = 주소 수 −
// archetypeNodes, 원형 노드 주소의 instancePath는 MaxPrefabNestingDepth 이하·원소 0 없음, 추가 노드
// 주소의 instancePath는 빔) → NodeGuid 0·(instancePath, NodeGuid) 중복 → 값 항목(주소 1..주소
// 수이고 NestedInstance 추가 노드가 아님, 원형 노드 주소의 경로 첫 원소가 추가 노드 NodeGuid면 그
// 노드는 NestedInstance, 사슬이 비지 않고 MaxPropertyPathSteps 이하이며 필드 ID 0 없음, WireType이
// 알려진 값, 정렬·같은 (주소, 사슬) 하나, 같은 주소에서 한 사슬이 다른 사슬의 접두 아님) → key
// 항목(주소·사슬 같은 규칙, keyKind가 Map 키 종류이고 key가 그 정규형, removed면 값 칸 빔,
// valueWireType 0이면 value 빔(빈 String처럼 빈 값은 있다), valueWireType이 0이 아니면 알려진 값,
// 정렬·같은 (주소, 사슬, keyKind, key) 하나) → 값·key 공존(같은 주소에서 값 사슬과 key 사슬이
// 같거나 한쪽이 다른 쪽의 접두) → 추가 노드(Object는 type이 0 아님·subobject 0·parent가 0 또는
// 자기보다 앞의 NestedInstance 아닌 주소, DeclaredSubobject는 parent가 자기보다 앞 추가 Object
// 노드·subobject 0 아님·type 0·같은 (parent, subobject) 하나, NestedInstance는
// parent·type·subobject 0·name None·schemaVersion 0·record 빔·prefab 비지 않음· transform 유효,
// Object·DeclaredSubobject는 prefab null·transform 기본값) → removed(1..archetypeNodes,
// 오름차순·중복 없음) → typeVersions(type 0 아님, TypeId 오름차순·중복 없음).
//
// 오류(failure 진단): 한도 CapacityExceeded·PrefabOverrideLimit, NodeGuid 0·중복은 Caller
// InvalidArgument·Loaded CorruptData와 PrefabDuplicateNodeGuid, 그 밖의 규칙 위반은 Caller
// InvalidArgument·PrefabOverridePathInvalid, Loaded CorruptData·CorruptPackage, 할당 실패
// OutOfMemory(진단 None).
//
// 사용 예(spawn 전):
//   AssetDiagnostic failure;
//   if (auto valid = ValidatePrefabOverrideSet(allocator, set, PrefabOverrideSource::Caller,
//                                              &failure);
//       !valid) {
//       return valid;
//   }
ROCKS_PREFAB_API Result<void>
ValidatePrefabOverrideSet(Allocator& allocator, const PrefabOverrideSet& set,
                          PrefabOverrideSource source, AssetDiagnostic* failure = nullptr) noexcept;

// source의 깊은 사본을 out에 쓴다(Docs/Design/Prefab 14.5절 — 추적 인스턴스 항목이 쥔다). out은
// 들어올 때 비우고 out의 allocator로 채운다. 어느 스레드에서나 부른다(source만 읽는다).
//
// 오류: source와 out이 같은 객체 InvalidArgument, 할당 실패 OutOfMemory(out은 빈 집합).
//
// 사용 예:
//   PrefabOverrideSet copy(allocator);
//   if (auto copied = CopyPrefabOverrideSet(set, copy); !copied) { return copied; }
ROCKS_PREFAB_API Result<void> CopyPrefabOverrideSet(const PrefabOverrideSet& source,
                                                    PrefabOverrideSet& out) noexcept;

// set을 빈 집합으로 둔다(배열 원소를 지우고 archetypeNodes = 0, allocator는 그대로다). 실패한
// 변환이 결과를 비울 때 쓴다. 어느 스레드에서나 부른다(set만 바꾼다).
//
// 사용 예:
//   if (!converted) { ClearPrefabOverrideSet(out); return converted; }
ROCKS_PREFAB_API void ClearPrefabOverrideSet(PrefabOverrideSet& set) noexcept;

// set의 payload byte 안 null이 아닌 Soft 값(SoftObjectReference — asset + 객체 경로)을 스키마 없이
// 모아 out에 합친다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.3절 N2). 걷는 곳은 값
// 항목 payload, key 항목의 Map 값, Soft 종류 key(PathKey byte = wire payload), 추가 노드 record다.
// 리플렉션 인코딩은 payload byte 안을 보지 못하므로 레벨·prefab 저장이 이 값을 의존 표에 더한다.
// 검토·carry 항목(옛 버전 payload)도 걸으므로 EditorOnly·LazyLoad·Required는 모른다(EditorOnly를
// 나누려면 아래 고르기 꼴을 쓴다). out은 결과가
// (asset Guid high·low, 경로 byte) 순 정렬·중복 없음이 되게 합친다(들어올 때 그 순서여야 한다 —
// 이 함수의 출력이나 빈 배열). Bytes 블록·모르는 tag처럼 걷지 못한 자리가 있으면 Debug 로그를
// 남긴다(그 안 Soft 값은 놓친다). 어느 스레드에서나 부른다(set만 읽는다).
//
// 사용 예(prefab 저장 — 자기 overrides와 중첩 배치 overrides):
//   Array<SoftObjectRef<>> values(allocator);
//   if (auto done = CollectPrefabOverrideSoftValues(allocator, asset.overrides, values); !done) {
//       return done;
//   }
//
// 오류: payload·key·record 손상 CorruptData, 중첩 깊이 한도 CapacityExceeded, 할당 실패
// OutOfMemory. 실패하면 out은 들어올 때 그대로다.
ROCKS_PREFAB_API Result<void> CollectPrefabOverrideSoftValues(Allocator& allocator,
                                                              const PrefabOverrideSet& set,
                                                              Array<SoftObjectRef<>>& out) noexcept;

// Soft 값 모으기가 걸을 자리를 고르는 콜백이다(타입을 아는 쪽이 준다 — 이 모듈은 payload를 스키마
// 없이 걷는다). null 콜백은 모두 걷는다. 콜백은 모으기 호출 동안만 불린다.
struct PrefabSoftValueFilter {
    void* user = nullptr;
    // 값·key 항목의 단위 경로(필드 ID 사슬 — 비지 않는다)를 걸을지다.
    bool (*acceptPath)(void* user, Span<const Guid> path) noexcept = nullptr;
    // set.added[index]의 record 대신 걸을 record다(빈 Span이면 건너뛴다). 다음 호출까지
    // 유효하면 된다. record가 빈 노드에는 부르지 않는다.
    Result<Span<const uint8>> (*selectRecord)(void* user, usize index) noexcept = nullptr;
};

// 위와 같되 filter가 고른 자리만 걷는다.
//
// 사용 예(PrefabEditor가 EditorOnly 필드가 아닌 자리의 값만 모은다):
//   PrefabSoftValueFilter filter;
//   filter.user = &schemas;
//   filter.acceptPath = &AcceptRuntimePath;
//   auto done = CollectPrefabOverrideSoftValues(allocator, set, filter, runtimeValues);
//
// 오류: 위와 같고, selectRecord의 오류는 그대로다.
ROCKS_PREFAB_API Result<void> CollectPrefabOverrideSoftValues(Allocator& allocator,
                                                              const PrefabOverrideSet& set,
                                                              const PrefabSoftValueFilter& filter,
                                                              Array<SoftObjectRef<>>& out) noexcept;

// set의 payload byte 안 0이 아닌 Guid 값(Guid·AssetId·ClassRef 필드 — wire는 구별하지 않는다)을 out
// 끝에 더한다. 걷는 곳은 CollectPrefabOverrideSoftValues와 같다(key는 ClassRef 종류만). 순서와
// 중복은 정하지 않는다. override가 고른 클래스를 찾는 쪽이 등록한 클래스의 TypeId만 고른다
// (Docs/Design/SparksRelease.ko.md 4.1.1절). 어느 스레드에서나 부른다(set만 읽는다).
//
// 사용 예:
//   Array<Guid> values(allocator);
//   auto done = CollectPrefabOverrideGuids(allocator, placement.overrides, values);
//
// 오류: CollectPrefabOverrideSoftValues와 같다. 실패하면 out에 일부가 더해졌을 수 있다.
ROCKS_PREFAB_API Result<void> CollectPrefabOverrideGuids(Allocator& allocator,
                                                         const PrefabOverrideSet& set,
                                                         Array<Guid>& out) noexcept;

// set의 payload byte 안 Soft 값 asset을 table(from 오름차순 — PackageAssetRemap.h)로 제자리에서
// 바꾼다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G5).
// CollectPrefabOverrideSoftValues와 같은 곳을 걷는다. 리플렉션 인코딩·writer는 payload 안을 보지
// 못하므로 복제 hook이 사본 칸의 override 집합에 부른다(평범한 복제는 원본 → 사본 하나, 묶음 복제는
// 묶음 표). Soft 종류 key를 바꾸면 keys를 다시 정렬한다(차례 규칙 — 13.3절). 걷지 못한 자리가
// 있으면 Debug 로그를 남긴다(그 안 Soft 값은 바꾸지 못한다). 어느 스레드에서나 부른다(set만
// 바꾼다).
//
// 사용 예(복제 hook — 사본 칸의 집합):
//   const PackageAssetRemap table[] = {{original, copy}};
//   if (auto done = RewritePrefabOverrideSoftValues(allocator, asset.overrides, table); !done) {
//       return Result<void>::Failure(done.Error());
//   }
//
// 반환: 바꾼 Soft 값 수. 오류: payload·key·record 손상 CorruptData, 중첩 깊이 한도
// CapacityExceeded, 다시 정렬한 keys에 같은 항목 둘(표가 서로 다른 key를 같은 값으로 모음)
// InvalidArgument, 할당 실패 OutOfMemory. 실패하면 set은 앞에서 바꾼 값까지 바뀐 채다(부르는 쪽이
// 사본에 부른다).
ROCKS_PREFAB_API Result<usize>
RewritePrefabOverrideSoftValues(Allocator& scratch, PrefabOverrideSet& set,
                                Span<const PackageAssetRemap> table) noexcept;

// 위와 같되 새 id를 remap(user, asset — 바꾸지 않으면 asset 그대로)으로 묻는다(표를 모르는
// 쪽 — 레벨 배치 hook이 EntityRemapAssets의 softAsset·user를 그대로 넘긴다). remap null은
// InvalidArgument다.
ROCKS_PREFAB_API Result<usize> RewritePrefabOverrideSoftValues(Allocator& scratch,
                                                               PrefabOverrideSet& set,
                                                               WireSoftRemap remap,
                                                               void* user) noexcept;

// set의 payload byte 안 에셋 문구(Localized Text) id를 DeriveDuplicatedTextId(owner, 옛 id)로
// 제자리에서 바꾼다(Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md 4.2절 LZ5c2a2 —
// 리플렉션 인코딩·writer는 payload 안을 보지 못한다). owner는 복제면 사본 id, 제자리 재발급이면
// 자기 id다. chosen이 비면 모든 id(복제), 아니면 그 목록(GuidLess 엄격 오름차순·null 없음 —
// IsChosenTextIdList)에 든 id만 바꾼다(text-fix-ids 제자리 재발급 — Docs/Design/Localization
// 7.3절 "LZ5c3e2b1 구현 규칙"). values payload, keys의 값 payload, added record를 걷는다(key
// byte는 PathKey 정규형이라 Text가 없다 — 차례는 그대로다). 비어 있음·Invariant·코드 문구는
// 그대로다. payload에는 기준 비교가 없으므로 클래스 기본값과 같은 id여도 바꾼다. 걷지 못한
// 자리가 있으면 Debug 로그를 남긴다. 복제 hook이 사본 칸의 집합(Prefab 자기 집합·중첩 배치)과 레벨
// 배치 hook이 사본 본문의 배치 집합에 부른다. 어느 스레드에서나 부른다(set만 바꾼다).
//
// 사용 예(복제 hook — 사본 칸의 집합):
//   auto done = RewritePrefabOverrideTextIds(allocator, copyFields.overrides, copy, {});
//   if (!done) { return Result<void>::Failure(done.Error()); }
//
// 사용 예(제자리 재발급 — 고른 id만, chosen은 정렬된 목록):
//   auto done = RewritePrefabOverrideTextIds(allocator, placement->overrides, self, chosen);
//
// 반환: 바꾼 Text 값 수(고르지 않아 그대로인 값은 세지 않는다). 오류: owner null·chosen이 목록
// 꼴이 아님 InvalidArgument, payload·record·Text 손상 CorruptData,
// 중첩 깊이 한도 CapacityExceeded, 할당 실패 OutOfMemory. 실패하면 set은 앞에서 바꾼 값까지 바뀐
// 채다(부르는 쪽이 사본에 부른다).
ROCKS_PREFAB_API Result<usize> RewritePrefabOverrideTextIds(Allocator& scratch,
                                                            PrefabOverrideSet& set, AssetId owner,
                                                            Span<const Guid> chosen) noexcept;

// override 집합에서 Text 값이 나온 자리다(ScanPrefabOverrideTexts). kind는 목록, index는 그 목록
// 안 차례다(부르는 쪽이 set.values[index].path 등으로 자리 글자를 짓는다).
struct PrefabOverrideTextSite {
    enum class Kind : uint8 {
        Value,
        Key,
        Added,
    };

    Kind kind = Kind::Value;
    usize index = 0;
};

// ScanPrefabOverrideTexts가 Text 값마다 부르는 콜백이다. value는 부름 동안만 산다(문자열을 쓰려면
// 복사한다). 실패하면 걷기를 멈추고 그 오류를 돌려준다.
using PrefabOverrideTextVisit = Result<void> (*)(void* user, const PrefabOverrideTextSite& site,
                                                 const TextWireValue& value) noexcept;

// set의 payload byte 안 에셋 문구(Localized)·코드 문구(CodeLiteral) Text 값을 읽기만 하며
// visit에 넘긴다(Docs/Design/Localization/07-TranslationFiles/07.03-TextSync.ko.md LZ5c3d2a —
// text-sync 에셋 모으기가 배치·프리팹 override에 저장된 문구를 모은다).
// RewritePrefabOverrideTextIds와 같은 곳을 같은 차례로 걷는다: values payload, keys의 값 payload(값
// 없는 key는 건너뛴다 — key byte는 PathKey 정규형이라 Text가 없다), added record(빈 record는
// 건너뛴다). 비어 있음·Invariant는 넘기지 않는다. 걷지 못한 자리(Bytes wire 등)는 opaque로 세기만
// 한다(판정은 부르는 쪽이 한다). set을 바꾸지 않는다. 어느 스레드에서나 부른다.
//
// 사용 예:
//   auto scan = ScanPrefabOverrideTexts(allocator, placement.overrides, &CollectText, &texts);
//   if (!scan) { return Result<void>::Failure(scan.Error()); }
//   if (scan.Value().opaque != 0) { /* 이 에셋은 모으기 실패 */ }
//
// 콜백에서 값을 읽으려면 부르는 쪽이 <Serialization/TextWire.h>를 include한다(Serialization 의존).
//
// 반환: 모든 payload에 걸친 visited 합과 opaque 합(WireTextScan). 오류: visit null InvalidArgument,
// visit 실패는 그 오류, payload·record·Text 손상 CorruptData, 중첩 깊이 한도 CapacityExceeded, 할당
// 실패 OutOfMemory.
ROCKS_PREFAB_API Result<WireTextScan> ScanPrefabOverrideTexts(Allocator& scratch,
                                                              const PrefabOverrideSet& set,
                                                              PrefabOverrideTextVisit visit,
                                                              void* user) noexcept;

} // namespace rocks
