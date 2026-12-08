# prefab 설계 — PF4 override 구현 명세

[목차](README.ko.md)

## 13. PF4 구현 명세

기준일 2026-12-08(개정 6, PF4b 구현 반영 — 13.12절). 5.2절 PF4 행과 3.5·3.7절(override 몫)을 구현 단위로 내린다. 3.5·3.7·3.8·3.11절과 다르면 이 장이 정본이다(13.2절 결정). 근거 코드는 2026-12-08 `feature/engine-runtime`(28d51ddf9)이다.

### 13.1 범위

- 들어가는 것: override 집합 형식 `PrefabOverrideSet`(노드 주소 표·값·Map/Set key·노드 추가·삭제·타입 버전), Core 보강(참조 번호를 정하는 객체 Record 인코딩, Record 단위 조회, graph 노드 Record 목록, staged 객체에 부분 Record 적용, 되돌리기 계획의 기준 일반화), WorldBody·graph 보강(노드 건너뛰기 표지·적용 뒤 hook·선언 subobject 목록 정리), override를 담은 spawn, 편집기 수집(명시 집합 ∪ 원형과 다른 값)·Map/Set key 추출·되돌리기.
- 빠지는 것(뒤 단계): 추적 인스턴스와 그 장부의 명시 집합 보관·레벨 배치 `PrefabPlacement`·로드 때 전파와 override 마이그레이션·최상위 root Transform override(앵커)·Event 필드 override·구조 필드 되돌리기·지운 노드 되살리기(PF5 — 13.2절 P4-D4·P4-D10·P4-D11), variant `PrefabAsset.overrides`·중첩 노드 주소 경로·그래프 사이 참조(PF6), 쿠킹이 고아 override를 거부하기·EditorOnly 항목 걷어 내기(PF8), Apply to source·Make variant(PF6 뒤).

### 13.2 결정

- **P4-D1 단위 경로는 필드 ID 사슬과 key 하나다**(CU4 `OwnedPropertyPath`를 기다리지 않는다): override 단위는 정규화가 원소·key 단계에서 자르므로(A5b `AddOverrideUnits` — `OR/OverrideSet.h:73-79`) 값 override 경로는 늘 필드 ID 사슬이고, Map·Set key 항목은 그 사슬 + key 하나다. 저장 경로는 `Array<Guid>`(사슬)와 key 칸이다. 일반 소유형 경로와 그 Record 형식은 CU4가 정한다(RX 20절 열린 문제는 그대로 — PF4는 그 부분 집합만 쓴다).
- **P4-D2 노드 주소 표는 수집 때 원형 노드 순서 + 추가 노드다**: 주소 번호 k(1부터)는 k ≤ `archetypeNodes`면 수집 때 원형 k번 노드(그 NodeGuid), 그 뒤는 추가 노드다. 그래서 수집의 참조 번호가 원형 본문 Record의 참조 번호와 같아 byte 비교가 그대로 된다 — 근거: graph v2 Record의 노드 참조는 NodeTable 위치 + 1이고 PrefabBody 본문에는 외부 참조 비트·BaseOuter가 없다(11.4절 — 외부 참조 0), 클래스·subobject 기본값 레코드의 참조 칸은 null이며, 선언 subobject를 가리키는 Root·부착 부모 필드는 강제 쓰기라 본문에 늘 있다(10.4절). 다른 원형(전파 — 노드 순서가 바뀐 원형)에 적용할 때는 번호 → 주소 표 NodeGuid → 새 원형 노드로 푼다(payload를 다시 쓰지 않는다 — decode 문맥이 번호를 handle로 바꾼다). 값: override가 있는 인스턴스는 원형 노드마다 16 byte(NodeGuid)를 더 쓴다. 참조된 주소만 남기는 압축은 payload 번호 다시 쓰기가 필요해 하지 않는다(PF5 배치 크기를 재고 다시 본다).
- **P4-D3 적용은 staged 부분 Record, 되돌리기는 기준 일반화한 `PlanRevert`다**: 분리 상자(`PathDetach`) 경로는 강한 참조·Registry 컨테이너를 담은 값을 다루지 못하므로(`OR/DetachedPath.h:308-328`, `OR/PathTarget.h:35-44`) 3.5절이 예고한 상자 decode + attach를 버린다. spawn 적용은 **단위까지의 중첩 struct Record로 만든 부분 Record**를 graph ApplyFields의 필드 decoder(참조 resolver·staged 간선·Registry 컨테이너·InstancedStruct를 이미 다 한다)로 staged 객체에 쓴다 — `ApplyPartialRecord`(13.4절). 누락 = 그대로 규칙이 비Atomic struct 멤버 단위를 그대로 덮는다. 게시된 객체 되돌리기는 3.5절대로 `PlanRevert`의 기준을 일반화한다(`PlanDefaultValues`가 기준 payload와 참조 resolver를 받는다 — `EmitRevertValue`는 이미 payload 기반이다). 재생은 `ApplyRevert`라 setter 필드(ReadOnly + Apply)는 setter로 간다(CN-D14).
- **P4-D4 override 마이그레이션은 PF5다**: 노드 타입의 저장 스키마 버전이 지금과 다르면 PF4는 그 노드의 값·key 항목을 고아로 두고 `PrefabOverrideNeedsReview`를 낸다. 3.7절 D19(부분 Record migrate)는 로드 때 전파와 함께 PF5에서 한다.
- **P4-D5 노드 삭제는 graph 건너뛰기 표지다**: 삭제 항목의 노드와 그 Outer 자손을 만들지 않는다(13.5절). LP9 `skipUnknownNodeTypes`와 달리 **Required 참조로 번지지 않는다** — 삭제한 노드를 Required로 가리키는 노드는 null로 남고 Required 검사가 spawn을 실패시킨다(3.7절 충돌 표). 삭제한 노드를 가리키는 값은 null이고 `PrefabReferenceToRemovedNode` 진단이다. 다중 루트 원형의 첫 루트(노드 1)도 지울 수 있다(staged 경로 — 편의 복원만 노드 1을 막는다). **루트 규칙**: 삭제 뒤 실효 루트(원형 루트 − 삭제 + 추가 루트)가 하나 이상이면 된다 — 원형 루트를 모두 지우고 추가 루트만 남겨도 된다. 3.5절 "루트가 하나뿐인 원형의 루트는 지울 수 없다"를 이것으로 일반화한다(spawn·수집이 같은 규칙).
- **P4-D6 명시 집합은 호출자가 쥔다**: `PrefabExplicitOverrides`(PrefabEditor — NodeGuid별 단위 집합·key 항목)를 편집기 쪽이 쥐고 수집에 넘긴다. PF5가 추적 인스턴스 장부로 옮긴다. 런타임에는 없다.
- **P4-D7 모듈 배치**: 형식·검증·spawn 적용은 Prefab(런타임), 수집·명시 집합·key 추출·되돌리기는 PrefabEditor(편집기 전용).
- **P4-D8 key 단위는 Set과 단일 값 Map만이다**: key 항목 적용은 staged 경로 연산(`PathInsertKey`·`PathWrite`·`PathEraseKey`)인데, `ObjectRefMap`(Registry 컨테이너)은 staged 경로가 `Unsupported(NoPathAccess)`이고 값이 struct·InstancedStruct인 Map 항목 값은 단일 값 쓰기로 바꿀 수 없다. 그래서 key 단위는 key(Set 원소·Map key)가 PathKey 정규형으로 나타나는 Set과, 그런 key에 값이 단일 값(참조 아님)인 Map만이고, 그 밖의 Set·Map은 필드 통째 값 항목이다(부분 Record 적용이 통째로 쓴다). 3.5절 "Map·Set은 key 단위"의 예외다.
- **P4-D9 소유 목록은 `TypeSchema::subobjectListField`다**: Actor `components`처럼 노드 구조가 다시 만드는 목록은 Core 메타데이터 `subobjectListField`(`Meta/TypeSchema.h:886-892`, `WD/Actor.h:117` `SubobjectList = "components"`)로 안다. 그 필드는 수집·적용 대상이 아니고(3.5절), 건너뛴 원소의 null 정리는 목록을 다시 짜는 `ConstructionContext::RestoreDeclaredSubobjectList`(2b)가 한다(13.5절).
- **P4-D10 spawn이 정하는 값은 수집하지 않는다**: PF3 spawn이 인스턴스마다 쓰는 값은 원형 본문과 늘 다르므로 수집 단위에서 뺀다 — Actor `entityGuid`(정체성 — 파생 ID), `skippedFlags` 필드(DuplicateTransient·NonTryoutDuplicateTransient — spawn은 생성자 값), 최상위 root의 `relativeTransform`·부착 부모(구움·`attachParent` — 인스턴스 배치), owner·instigator(spawn 인자). 같은 규칙을 추가 노드 Record에도 쓴다 — 추가 Actor의 `entityGuid`, `skippedFlags` 필드, 추가 루트의 `relativeTransform`·부착 부모·owner·instigator는 기록하지 않는다(추가 루트는 인스턴스와 같은 구움 Transform으로 놓인다 — 추가 루트 배치 override도 PF5 앵커). 인스턴스 안 `SoftEntityId` 값은 수집 때 파생 ID → NodeGuid(원형 노드와 추가 노드 모두)로 되돌려 기록하고(13.7절), spawn은 staged Actor의 `entityGuid`를 NodeGuid로 둔 채 override를 적용한 뒤 다시 매긴다(13.6절 5). 최상위 root Transform override는 PF5 앵커(3.10절)와 함께 한다.
- **P4-D11 Event 필드 override는 PF5다**: 바인딩 복원은 Commit 뒤 graph 2d(`FinishWorldBodyCommit`)이고 override 적용은 Commit 전이라 같은 길에 넣을 수 없다. PF4 수집은 Event 필드가 원형과 다르면 기록하지 않고 `PrefabOverridePathInvalid` 진단을 낸다(조용히 버리지 않는다). spawn은 Event 필드 항목을 InvalidArgument·`PrefabOverridePathInvalid`로 거부한다.
- **P4-D12 cooked 규칙**: Cooked 구성 `PrefabWorld`에서 고아·검토 항목은 InvalidArgument(spawn 실패 — 3.11절), 편집기 구성에서는 진단만이다. EditorOnly 경로 항목과 EditorOnly 타입 추가 노드는 Cooked에서 적용·생성하지 않는다(진단 없음 — PF8 쿠킹이 걷어 낸다). 편집기에서 수집한 payload(Atomic struct·InstancedStruct·배열 원소 struct)와 추가 노드 Record 안의 EditorOnly 필드·멤버는 Cooked `ApplyPartialRecord`가 거부하지 않고 건너뛴다(`FieldDecodePolicy::skippedFlags`에 EditorOnly — `excludedFlags`는 거부라 쓰지 않는다). editor data를 컴파일에서 뺀 빌드에서는 그 멤버가 스키마에 없으므로 codec의 모르는 필드 건너뛰기(`SkipUnknownField`)가 넘긴다 — 단위 경로 자체가 스키마에 없을 때만 고아다(13.4절 `MakeUnitRecord`).

### 13.3 형식 `PrefabOverrideSet`(PF4c)

Prefab 모듈 리플렉션 struct다(PF5 `PrefabPlacement`·PF6 `PrefabAsset.overrides`가 필드로 쓴다). 새 필드·타입은 `ids add`로 안정 ID를 등록한다.

```cpp
ROCKS_STRUCT() struct PrefabNodeAddress {
    ROCKS_PROPERTY() Array<Guid> instancePath;   // 중첩 경로(PF6 — PF4는 비어 있다)
    ROCKS_PROPERTY() Guid node;                  // NodeGuid
};
ROCKS_STRUCT() struct PrefabValueOverride {
    ROCKS_PROPERTY() uint32 address = 0;         // 주소 번호(1부터)
    ROCKS_PROPERTY() Array<Guid> path;           // 단위 경로(필드 ID 사슬)
    ROCKS_PROPERTY() uint32 wireType = 0;        // 단위 값 WireType
    ROCKS_PROPERTY() Array<uint8> payload;       // 단위 값(참조 = 주소 번호 U32, 0 = null)
};
ROCKS_STRUCT() struct PrefabKeyOverride {
    ROCKS_PROPERTY() uint32 address = 0;
    ROCKS_PROPERTY() Array<Guid> path;           // Set·단일 값 Map 필드까지의 사슬
    ROCKS_PROPERTY() uint32 keyKind = 0;         // ValueKind(PathKey 정규형 — PropertyPathSchema.h:24-35)
    ROCKS_PROPERTY() Array<uint8> key;
    ROCKS_PROPERTY() bool removed = false;       // 참이면 key 제거(값 칸은 빈다)
    ROCKS_PROPERTY() uint32 valueWireType = 0;   // Map 값(Set은 0)
    ROCKS_PROPERTY() Array<uint8> value;
};
ROCKS_ENUM() enum class PrefabAddedNodeKind : uint8 { Object, DeclaredSubobject };
ROCKS_STRUCT() struct PrefabAddedNode {
    ROCKS_PROPERTY() PrefabAddedNodeKind kind = PrefabAddedNodeKind::Object;
    ROCKS_PROPERTY() uint32 parent = 0;          // Outer 주소 번호(최상위 추가 Actor는 0). 선언 subobject면 소유 노드
    ROCKS_PROPERTY() Guid subobject;             // 선언 subobject의 SubobjectGuid(Object는 0)
    ROCKS_PROPERTY() TypeId type;                // Object만(선언 subobject는 소유 클래스가 정한다 — 0)
    ROCKS_PROPERTY() Name name;                  // Object Component의 이름(Actor·선언 subobject는 None)
    ROCKS_PROPERTY() uint32 schemaVersion = 0;
    ROCKS_PROPERTY() Array<uint8> record;        // 전부 저장 Record(참조 = 주소 번호, 소유 목록 필드 없음)
};
ROCKS_STRUCT() struct PrefabTypeVersion {
    ROCKS_PROPERTY() TypeId type;
    ROCKS_PROPERTY() uint32 version = 0;
};
ROCKS_STRUCT() struct PrefabOverrideSet {
    ROCKS_PROPERTY() Array<PrefabNodeAddress> addresses;   // 원형 노드(수집 때 순서) + 추가 노드
    ROCKS_PROPERTY() uint32 archetypeNodes = 0;            // addresses 앞부분의 원형 노드 수
    ROCKS_PROPERTY() Array<PrefabValueOverride> values;
    ROCKS_PROPERTY() Array<PrefabKeyOverride> keys;
    ROCKS_PROPERTY() Array<PrefabAddedNode> added;         // addresses[archetypeNodes + i]의 노드
    ROCKS_PROPERTY() Array<uint32> removed;                // 삭제한 원형 노드 주소 번호
    ROCKS_PROPERTY() Array<PrefabTypeVersion> typeVersions;// 값·key 항목 대상 노드 타입의 저장 버전
};
```

- **선언 subobject 추가 노드**: 추가 노드(Object)가 가진 선언 subobject는 그 노드를 만들 때 instancing이 저절로 만든다. 그래서 따로 만들지 않고 `{kind DeclaredSubobject, parent = 소유 추가 노드, subobject}`로 묶기만 한다(graph 노드 종류 1과 같은 규칙 — 10.4절). Record는 만든 subobject 위에 적용한다.
- **정렬·결정성**: `values`·`keys`는 (주소, 사슬 사전 순, key byte) 순, `removed`는 오름차순, `typeVersions`는 TypeId 순, `added`는 수집 순(13.7절)이다. 같은 인스턴스 상태면 같은 byte다.
- **검증** `ValidatePrefabOverrideSet(set, types)`(spawn 전·로드 뒤): `archetypeNodes ≤ addresses` 수, `added` 수 = `addresses` 수 − `archetypeNodes`, 주소 NodeGuid 0·중복 없음(`PrefabDuplicateNodeGuid`), 항목 주소 번호 1..주소 수, 같은 (주소, 사슬) 값 항목 하나·같은 (주소, 사슬, key) key 항목 하나, 같은 주소에서 한 사슬이 다른 사슬의 접두인 값 항목 쌍 거부(struct 통째 + 그 멤버), 같은 필드의 값 항목과 key 항목 공존 거부(3.5절 — 저장이 key 항목을 지운다, 로드가 보면 손상), 빈 사슬 거부, 추가 노드 부모는 0(Object Actor만) 또는 자기보다 앞 주소, DeclaredSubobject는 부모가 0이 아니고 subobject가 0이 아님·Object는 type이 0이 아님, `removed`는 원형 노드 번호만, payload 안 참조 번호 범위는 적용 때 본다(13.6절), 한도. 어기면 `InvalidArgument`(로드 경로는 `CorruptPackage`)·`PrefabOverridePathInvalid`.
- **한도**(`PrefabLimits.h` — 3.8절 이름·값 그대로): `MaxPrefabOverrides`(값 + key + 추가 + 삭제 항목 합 65536), `MaxPrefabOverrideAddresses`(65536), `MaxPrefabOverrideValueBytes`(항목 payload·추가 노드 Record 1 MiB), `MaxPrefabOverrideSetBytes`(집합 전체 byte 64 MiB). 넘으면 `CapacityExceeded`·`PrefabOverrideLimit`.

### 13.4 Core 보강(PF4a1·PF4a2·PF4f)

- **`EncodeObjectRecord`**(ObjectSerialization `ObjectRecord.h`, PF4a1): 게시된 객체 하나의 전부 저장 Record(기준 없음 — 모든 비Transient 필드, 스키마 순서)다. 참조는 `ObjectRecordReferences::number(target, weak, user) → Result<uint32>`(null·죽은 weak은 콜백 없이 0, 생존·기대 형식 검사 뒤 콜백)로 쓴다. `graph_detail::EncodeObjectFields`와 `FieldEncodeContext::WriteReferenceWire` 하위 클래스로 만든다. 콜백 실패는 그 오류로 끝낸다. 옵션: `policy.excludedFlags`, 건너뛸 최상위 필드 `skipFields`(소유 목록·P4-D10), `events`(이벤트 바인딩 기록 — P4-D11 진단용 비교).
- **`RewriteRecordGuids`**(같은 헤더, PF4a1): `SoftEntityId`는 World 타입이라 Core 인코더가 알아볼 수 없다. 그래서 인코딩 뒤 Record byte를 wire만 보고 따라가(필드·멤버 Record, Record 목록, Optional 안, Map 값, InstancedStruct) schema가 지정 struct인 Record의 지정 Guid 멤버를 제자리에서 바꾼다(16 byte 덮어쓰기 — 배치 그대로). 수집은 `SoftEntityId` 타입·`entity` 필드로 파생 ID → NodeGuid를 되돌린다.
- **Record 단위 조회**(ObjectSerialization `ObjectRecord.h`, PF4a1): `FindRecordUnit(scratch, record, path, RecordUnit& unit, bool& found)`(중첩 struct Record로 내려간다 — 없는 단계는 found 거짓), `ReadKeyedEntries(wireType, payload, KeyedEntries&)`(Set·Map payload의 key·값 조각 — `WireSlot.h` 배치, key 자리 wire와 단일 값 Map 값만. wire만 보므로 참조 원소(U32)도 받는다 — key 단위 여부는 수집이 FieldSchema로 정한다, P4-D8), 단위 열거는 ObjectRuntime `OverrideSet.h`의 `ForEachOverrideUnit(lease, visit, user)`(이벤트·Transient 아닌 최상위 필드마다 `VisitUnits`·`ExpandLeaves`와 같은 정규화 — 정규화를 한 벌로 둔다)다.
- **graph 노드 Record** `GraphNodeTableEntry::record`(ObjectGraph.h `ReadGraphNodeTable`, PF4a1): 노드 항목에 그 Record span을 더한다(envelope를 두 번 읽지 않는다). Record 내용은 검증하지 않는다(입력은 해석이 이미 검증한 원형 본문).
- **노드 기준 Record** `AcquireNodeBaseline(node, const TypeLease* owner, Guid subobject, configuration, scratch) → NodeBaseline{present, record}`(ClassDefaults.h, PF4a1): 그래프 저장 `NodeBaselineRecord`(GraphSave.cpp:644-714)를 공개한다 — 선언 subobject 노드는 소유 클래스의 subobject 기본값 레코드, 그 밖은 클래스 레코드, 레코드 없는 타입은 빈 값. 저장과 수집·되돌리기가 같은 함수를 쓴다(본문 Record가 이 기준 대비 차이다).
- **`ApplyPartialRecord`**(ObjectSerialization `PartialRecord.h`, PF4a2): `ApplyPartialRecord(Allocator&, ConstructionContext&, ObjectHandle staged, Span<const uint8> record, const PartialRecordReferences& references, const PartialRecordOptions& = {})`(옵션은 `limits`·`policy`·`hooks` — 그래프 로드와 같은 한도·진단 규칙). record는 그 객체 타입의 Record이고 있는 필드·멤버만 쓴다(누락 = 그대로). 필드마다 graph ApplyFields와 같은 두 단계(1단계 검증 — 대상 무변경, 2단계 staged 쓰기)를 `StandaloneDecodeContext`(StructRecord.cpp) 꼴 문맥으로 한다: 참조 값(U32)은 `references.resolve(wire, weak, user) → Result<ObjectHandle>`(0 = null, null을 주면 null, 범위 밖은 콜백이 CorruptData), Registry 컨테이너·InstancedStruct·Optional·struct 제자리 decode는 codec 그대로다. 소유 목록 필드(P4-D9)·Event 필드는 InvalidArgument다. staged는 이 트랜잭션의 공개 전 객체여야 하고(아니면 StaleHandle), Record schema·버전이 타입과 다르면 InvalidArgument, Transient 필드는 Unsupported, 제외·포함 필터 밖 필드는 CorruptData다(그래프 로드와 같다). 참조는 1단계가 콜백으로 풀고 `ConstructionContext::AcquireType`(생존 또는 이 트랜잭션의 공개 전 객체)으로 대상 형식을 확인해 기록하며(죽은 weak 대상은 null), 2단계는 같은 순서의 기록을 쓴다. 건너뛰는 값(`skippedFlags`)의 참조는 콜백을 부르지 않는다(진단이 두 번 나지 않게). struct 마이그레이션은 타입이 등록한 것만 쓴다(옵션 override 없음). 2단계 실패(할당 등)는 트랜잭션을 그 오류로 고정한다. 단위 하나를 쓸 때는 호출자가 `MakeUnitRecord(Allocator&, lease, path, wireType, payload, skippedFlags) → UnitRecord{skipped, record}`(같은 헤더 — 단위까지 중첩 struct Record로 감싼 부분 Record, 중첩 Record 버전은 그 struct의 지금 버전)로 감싼다. `MakeUnitRecord`는 감싸기 전에 경로를 스키마로 푼다: 없는 단계 NotFound(codec은 Record의 모르는 멤버를 조용히 넘기므로 사라진 멤버를 여기서 잡는다), 단위가 아닌 경로(비Atomic struct 끝·원소 단계) InvalidArgument, Event·소유 목록 필드 InvalidArgument, 스키마 wire와 다른 wireType TypeMismatch. 경로 위 플래그의 합이 `skippedFlags`와 겹치거나 에디터 데이터를 뺀 빌드에서 단계가 EditorOnly 필드면 `skipped`(적용 안 함 — Cooked의 EditorOnly 경로)다. Transient 단계도 InvalidArgument다.
  - 오류: 스키마·버전 다름 InvalidArgument, 모르는 필드·멤버는 적용이 unknownField 정책(Reject면 CorruptData, 기본은 진단 뒤 건너뜀)이고 사라진 경로의 NotFound는 `MakeUnitRecord`가 낸다(수집 쪽이 고아로 판정), 형식 다름 TypeMismatch, payload 손상 CorruptData, 참조 기대 형식 TypeMismatch, 다른 Registry의 참조 대상 WrongContext(weak도), 강한 참조 대상이 죽음 StaleHandle(죽은 weak는 null), staged 쓰기 오류. 1단계 실패는 대상을 바꾸지 않는다. 2단계는 할당 말고 실패하지 않는다(1단계가 예약한다) — 할당 실패는 transaction을 그 오류로 고정한다.
- **되돌리기 기준 일반화**(ObjectSerialization `ClassDefaults.h`, PF4f): `PlanRevertTo(registry, access, object, path, RevertBaseline{Span<const uint8> record, references}, scratch, out)` — `PlanDefaultValues`의 기준 레코드 고르기(ClassDefaultsRevert.cpp:402-411)를 인자로 받고, `RevertDecodeContext::ReadReference`가 resolver로 노드 번호를 handle로 바꾸며, 단일 값 배열·Set·단일 값 Map은 `PathClear` + 원소 넣기로 재생한다(RCM 185-188행 재생 규칙). Optional(안쪽이 무엇이든)·InstancedStruct 내용·struct 원소 배열·Registry 컨테이너·참조를 담은 Map은 Unsupported다(PF4 한계 — PF5 편집 World 모드의 노드 재생성으로 되돌린다). `PlanRevert`는 클래스 Editor 레코드를 기준으로 이것을 부른다.

### 13.5 graph·WorldBody 보강(PF4b)

- **graph 건너뛰기 표지** `ObjectGraphLoadOptions::skipNodes`(`Span<const uint8>` — local ID − 1 위치, 0이 아니면 건너뜀): 표지 노드와 Outer 사슬에 표지 노드가 있는 노드(선언 subobject 노드 포함)를 만들지 않는다. Required 참조로는 번지지 않는다(P4-D5 — 그 값은 null로 남아 Required 검사가 `RequiredMissing`으로 진단하고, spawn의 hook이 실패로 바꾼다). 편의 복원(`LoadObjectGraph`)에서 노드 1 표지는 InvalidArgument이고 단계형 복원은 허용한다. 건너뛴 노드를 가리키는 값은 null(LP9와 같은 적용 — 기대 형식 검사 없음)이고 hooks 진단은 내지 않는다(prefab이 `PrefabReferenceToRemovedNode`를 스스로 센다 — hooks 없이도 쓸 수 있다). `skipUnknownNodeTypes`와 함께면 합집합이다(삭제로 건너뛴 노드는 LP9 Required 번짐의 원인이 되지 않는다). 2a 뒤 `Nodes()`의 그 자리는 null이고 `GraphNodeSummary::removed`가 참이다(`skipped`도 참). 길이가 노드 수와 다르거나 선언 subobject 노드를 직접 표지하면(소유 객체가 늘 만든다 — 소유 노드를 표지한다) InvalidArgument. 구현은 1단계 노드 훑기에서 `LoadNode::removed`를 세우고 정체성 검사 자리만 잡는다(`NodeIdentityCheck::Skip`). WorldBody 해석은 삭제된 선언 subobject 노드가 있으면(타입이 빈 채 남는다) 타입 표의 쓰이지 않는 행을 손상으로 보지 않는다(LP9와 같다 — 삭제된 객체 노드는 NodeTable 타입으로 행을 쓴다). hooks가 없으면 Required 검사가 없어 삭제 노드를 가리키던 Required 값은 조용히 null로 남는다. 편의 복원에서 삭제한 노드를 거쳐야만 닿던 노드는 도달 검사가 CorruptData로 거부하고 단계형 복원은 고아로 만든다(LP9와 같다 — 호출자가 함께 표지한다).
- **선언 subobject 목록 null 정리**: `ConstructionContext::RestoreDeclaredSubobjectList`(2b — 소유 목록을 다시 짠다)가 건너뛴 노드 자리(null)를 목록에서 뺀다. graph 2b는 선언 subobject 표가 있거나 `subobjectListField`가 있는 객체 노드마다 부른다(표 없는 목록 타입은 바뀐 것이 없으면 쓰지 않는다). 그래서 graph로 읽은 목록에는 null이 없고 LP9 건너뛰기도 같이 정리된다. World `AdoptLevel`의 null 정리는 graph 밖 입력(직접 만든 Level)의 방어로 남긴다(P4-D9 — 본문 해석에서 오면 0개).
- **staged 소유 목록 붙이기** `ConstructionContext::AppendToSubobjectList(ObjectHandle owner, ObjectHandle item)`(ObjectRuntime): owner 타입의 `subobjectListField`(P4-D9) Registry 컨테이너 끝에 item을 staged로 붙인다(`AssignReferences`와 같은 staged 간선 — 리플렉션으로 필드를 찾는다). item은 생존 객체이거나 이 트랜잭션의 공개 전 객체다(Outer 확인은 Registry 내부 `GetOuterChecked` — `AcquireTypeChecked`와 같은 slot 규칙). 오류(모두 transaction 고정): owner 규칙(AcquireType), 목록 필드 없음·item null·item의 Outer가 owner가 아님·이미 목록에 있음 InvalidArgument, item이 생존·이 트랜잭션 객체가 아님 StaleHandle, 원소 기대 형식(목록 필드 `element.type` — 0이면 Object)을 만족하지 않음 TypeMismatch, 할당 실패 OutOfMemory. 추가 노드 생성(13.6절 3a)이 쓴다.
- **WorldBody**: `WorldBodyLoadOptions::skipNodes`(그대로 graph에 넘긴다)와 `afterApply`(`Result<void> (*)(ConstructionContext&, Span<const ObjectHandle> nodes, void* user)` + `afterApplyUser` — `StageWorldBodyObjects` 안 ApplyFields 뒤·CheckRequired 전에 부른다. 실패하면 그 오류로 transaction을 고정한다 — 조사 WorldBody.cpp:893-905). `CommitWorldBody`·`AdoptLevelBody`도 같은 Stage 함수를 지나므로 같은 자리에서 부른다. `skipNodes` 길이 불일치·선언 subobject 직접 표지는 호출자 오류라 `ValidateWorldBody`가 graph Validate 전에 `ReadGraphNodeTable`로 보고 InvalidArgument를 낸다(graph의 InvalidArgument는 본문 손상 CorruptData로 바뀌므로 — 표지가 있을 때만 읽는다).

### 13.6 override를 담은 spawn(PF4d)

`SpawnPrefabParams::overrides`가 null이 아니면(묶음은 인스턴스마다 다를 수 있다 — 같은 집합 포인터를 쓰는 인스턴스는 1의 대응을 한 번만 한다) 인스턴스마다:

1. **검증·대응**(Stage 전): `ValidatePrefabOverrideSet`. 원형 노드 주소(1..`archetypeNodes`)마다 NodeGuid로 지금 원형 노드 번호를 찾는다(`PrefabArchetype`의 NodeGuid 색인 — 해석 때 만든다, 11.5절). 없는 주소는 "사라진 노드"다. `typeVersions`의 버전이 지금 타입 버전과 다른 노드는 "검토 노드"다(P4-D4).
2. **삭제**: `removed`의 대응 노드로 건너뛰기 표지를 만든다. 선언 subobject 노드 삭제와 실효 루트가 0개가 되는 삭제(P4-D5 루트 규칙 — 추가 루트도 센다)는 InvalidArgument·`PrefabRemoveNotAllowed`(spawn 실패). 사라진 노드 삭제는 무시(3.7절 — 목적 달성). spawn은 해석 hooks를 늘 주고 그 hook이 `RequiredMissing`을 실패로 바꾼다(graph는 hooks가 없으면 Required 검사를 하지 않는다 — 13.5절, 삭제 노드를 Required로 가리키던 값이 조용히 공개되지 않게).
3. **Stage + `afterApply`**(Required 검사 전, staged 객체에): (a) 추가 노드를 주소 순으로 만든다 — Object는 타입·Outer(부모가 원형 노드면 그 handle, 앞 추가 노드면 그 handle)·이름으로 `Create` 뒤 선언 subobject가 있는 타입이면 `CreateDeclaredSubobjects`(graph 2a와 같다 — 소유 목록은 `RestoreDeclaredSubobjectList`가 짠다), 추가 Actor는 staged `entityGuid`를 그 NodeGuid로 둔다(P4-D10 — Remap이 찾는다). DeclaredSubobject는 소유 추가 노드의 선언 subobject handle을 찾아 쓴다(없으면 고아 — `PrefabOverrideOrphaned`). 부모가 사라졌거나 삭제·고아면 Actor 아닌 노드는 고아(`PrefabAddedNodeParentMissing`), 같은 Actor 안 이름이 겹치면 결정적 접미 `_<n>`(`PrefabNodeNameConflict`). 최상위 추가 Actor(부모 0)는 인스턴스의 추가 루트다. 추가 Component는 `AppendToSubobjectList`로 부모 Actor의 소유 목록 끝에 붙인다. Cooked에서 EditorOnly 타입 추가 노드는 만들지 않는다(P4-D12 — 그 자손·그것을 가리키는 값은 삭제와 같다). (b) 추가 노드 Record를 `ApplyPartialRecord`로 쓴다(spawn의 decode 정책 그대로 — `skippedFlags` 필드는 건너뛴다). (c) 값 항목을 순서대로 `ApplyPartialRecord(MakeUnitRecord(...))`. (d) key 항목: `removed`면 `PathEraseKey`(staged — 없으면 그대로), 아니면 Set은 `PathInsertKey`, Map은 key 단계 경로 `PathWrite`(값은 `ParseFieldValue`). 참조 번호는 주소 → handle(원형 노드면 Stage `Nodes()`, 추가 노드면 만든 handle, 사라졌거나 삭제·고아·만들지 않은 노드면 null + `PrefabReferenceToRemovedNode`, 주소 수 밖은 CorruptData)로 푼다.
4. **항목 적용 결과**: 사라진 노드·검토 노드·삭제 부분 트리 안 노드를 겨눈 항목은 적용하지 않고 고아(`PrefabOverrideOrphaned`·`PrefabOverrideNeedsReview`), 적용의 NotFound(경로 없음)는 고아, TypeMismatch는 고아(`PrefabOverrideTypeMismatch`), 소유 목록·Event 필드·spawn이 정하는 단위(P4-D10) 항목은 InvalidArgument·`PrefabOverridePathInvalid`, 그 밖의 오류는 spawn 실패. 고아·검토는 Cooked면 InvalidArgument다(P4-D12). Cooked에서 EditorOnly 경로 항목은 적용하지 않는다.
5. **실효 노드·루트**: 인스턴스마다 실효 노드 목록(원형 − 건너뛴 노드 + 추가 노드)과 실효 루트(원형 루트 − 삭제 + 추가 루트, 원형 루트 순서 뒤 주소 순)를 만들어 PF3이 원형 `rootNodes`·Stage `Nodes()`로 하던 모든 곳에 쓴다: Entity ID(추가 루트는 `DerivePrefabEntityId(instance, 추가 NodeGuid)`), 클러스터 가입(`PrepareActorCluster`), Commit roots·held, `RemapEntities`(대응표는 staged Actor의 `entityGuid` = NodeGuid → 파생 ID라 원형·추가 Actor를 가리키는 NodeGuid 값이 함께 바뀐다, P4-D10. 삭제·고아 Actor의 NodeGuid는 대응표에 null 대상으로 넣어 그 값을 null로 만들고 `PrefabReferenceToRemovedNode`. 조건은 `archetype.HoldsSoftEntityIds()` 또는 집합에 값·key·추가 항목이 있음 — override payload 안 `SoftEntityId`를 미리 알 수 없으므로 보수적으로 한다), `FinishWorldBodyCommit`, 편입 구간의 Actor 수(인스턴스마다 다르다 — 장부 계수는 실효 루트 수의 합). `PrefabSpawnResult.actors`는 실효 루트다.
6. **노드 대응 출력**: `SpawnPrefabArchetype`의 `nodes` 출력(원형 노드 순서 — 건너뛴 노드는 null)에 더해 `PrefabSpawnNodes* addedOut`(추가 노드 `{handle, NodeGuid}` 주소 순)을 둔다. 수집은 이 대응을 다시 받는다(13.7절 — 추가 Actor의 NodeGuid가 파생 entityGuid로 바뀌지 않게).
7. 그 뒤는 PF3과 같다. 묶음 나누기(`MaxPrefabInstanceNodes`)는 인스턴스의 실효 노드 수로 센다.
- **진단 수신**: `SpawnPrefabParams::issues`(`Array<PrefabOverrideIssue>*` — 들어올 때 비우지 않고 끝에 붙인다, null이면 종류별 Warning 로그 한 줄씩): `{AssetDiagnosticCode code; PrefabOverrideEntryKind kind; uint32 entry; Guid node}`. 실패하면 실패 전까지 붙인 진단이 남는다(실패 원인 진단은 `failure`). 진단만 있는 결과는 spawn 성공이다(편집기 구성).

### 13.7 편집기 수집(PF4e)

`CollectPrefabOverrides(PrefabWorld&, const PrefabArchetype&, const PrefabCollectInput&, PrefabOverrideSet& out, Array<PrefabOverrideIssue>* issues, AssetDiagnostic* failure)`(PrefabEditor). 입력: `instanceGuid`, `nodes`(원형 노드 순서의 인스턴스 handle — spawn의 `nodes` 출력, null·죽은 handle = 지운 노드), `added`(spawn의 추가 노드 대응 `{handle, NodeGuid}`), `addedRoots`(편집 중 더한 최상위 Actor), `guids`(편집 중 더한 노드의 NodeGuid — `PrefabNodeGuids`, 편집 세션이 기억한다), `explicitOverrides`(`PrefabExplicitOverrides*` — null 가능). 원형은 Editor 구성이어야 한다. 입력 인스턴스는 PF3 untracked spawn 결과라 최상위 root Transform·부착·owner는 수집하지 않는다(P4-D10).

1. **검사**: 살아 있는 `nodes[k]`의 타입이 원형 노드 k 타입과 같다(아니면 InvalidArgument), 같은 World·Registry.
2. **주소 표**: 원형 NodeGuid 전부(원형 순서) + 추가 노드. 추가 노드는 `added` 대응을 먼저(그 순서), 그 뒤 살아 있는 원형 Actor 노드와 `addedRoots`마다 `CollectInners`(DepthFirst) 결과 중 `nodes`·`added`에 없는 객체를 원형 Actor 노드 순서 → `addedRoots` 순서로 모은다(추가 루트 자신이 그 앞). 선언 subobject(생성 출처 ClassSubobject이고 Outer가 추가 노드)는 DeclaredSubobject 항목이다. 모으지 않는 것: Outer가 원형 노드인 ClassSubobject 출처(원형 저장 뒤 클래스에 더해진 선언 subobject — graph 2a가 다시 만든다), 생성 출처 Runtime(생성자·hook이 만든 객체 — spawn 때 같은 코드가 다시 만든다), Transient 객체·저장 불가 클래스(그래프 저장 `UnsaveablePolicy::Exclude`와 같은 판정). 이것들은 그 자손도 모으지 않는다. NodeGuid는 `added` 대응 → `guids` 순으로 묻는다(Actor도 entityGuid를 쓰지 않는다).
3. **삭제**: 죽은 `nodes[k]` 중 Outer 노드가 살아 있는 것(부분 트리의 꼭대기 — 루트는 늘 꼭대기)만 `removed`에 넣는다. 선언 subobject 삭제와 실효 루트 0개(P4-D5 루트 규칙)는 InvalidArgument·`PrefabRemoveNotAllowed`.
4. **값·key**: 살아 있는 원형 노드마다 `EncodeObjectRecord`(hooks는 원형 본문 저장과 같은 Soft 바꾸기 — WorldBody 공통 hook, 아니면 리디렉트 뒤 가짜 차이. 단위 조회는 노드마다 본문·기준·인스턴스 Record를 한 번씩 열어 색인을 다시 쓴다 — 단위마다 `FindRecordUnit`로 다시 열면 노드당 O(단위 × 필드)라 PF4e가 열린 reader를 재사용하는 조회를 더한다. 참조 번호 = 대상의 주소 번호 — 주소 표 밖 대상은 InvalidArgument·`PrefabExternalReference`, `SoftEntityId` = 인코딩 뒤 `RewriteRecordGuids`로 `DerivePrefabEntityId(instanceGuid, NodeGuid)` 표(원형 Actor 노드와 추가 Actor 노드 모두)의 파생 ID → NodeGuid 되돌림)로 인스턴스 Record를 만들고, `ForEachUnit` 단위마다 인스턴스 값과 원형 값(본문 노드 Record의 그 단위 → 없으면 `AcquireNodeBaseline` Record의 그 단위)을 (wireType, payload byte)로 비교한다. 다르거나 명시 집합에 있으면 기록한다 — Set·단일 값 Map이면 key 단위(양쪽 `ReadKeyedEntries` 비교 — 추가·변경·제거, 명시 key 항목은 같아도), 그 밖은 값 항목. 건너뛰는 단위: 소유 목록 필드(P4-D9), Transient, spawn이 정하는 단위(P4-D10). Event 필드가 다르면 기록하지 않고 `PrefabOverridePathInvalid`(P4-D11). 기록한 노드의 타입 버전을 `typeVersions`에 둔다.
5. **추가 노드**: 전부 저장 Record(`EncodeObjectRecord` — 소유 목록·Event·Transient와 P4-D10 단위(추가 Actor `entityGuid`, `skippedFlags` 필드, 추가 루트의 `relativeTransform`·부착 부모·owner·instigator) 빼고, 같은 참조·SoftEntityId 규칙), 부모 주소, 종류·타입·이름·버전. 추가 노드의 Event 필드에 바인딩이 있으면 기록하지 않고 `PrefabOverridePathInvalid`(P4-D11 — 원형 노드와 같다).
6. **편집 위치**: 값·key 항목의 최상위 필드가 `EditScope = "Archetype"`(UI 툴킷 7.3절 (a))이면 `PrefabEditScopeViolation` 진단(값은 기록 — 3.11절 편집기 규칙).
7. 정렬(13.3절)하고 `ValidatePrefabOverrideSet`. 실패하면 `out`은 빈다. `issues`는 13.6절과 같은 규칙이다.
- 고치지 않은 인스턴스는 빈 집합이다(P4-D2·P4-D10의 확인 — 시험).

### 13.8 명시 집합·key 추출·되돌리기(PF4e·PF4f)

- **`PrefabExplicitOverrides`**(PrefabEditor): NodeGuid별 `OverrideSet`(단위) + key 항목 목록(사슬, key). `Add(node, unitPath)`(`AddOverrideUnits` 정규화 — key 단위 필드(P4-D8)가 오면 InvalidArgument, key는 `AddKey`로만), `AddKey(node, path, key)`, `Remove`·`RemoveKey`·`Forget(node)`.
- **key 추출** `RecordPrefabKeyChanges(explicit, node, path, const DetachedValue& before, registry, access, object)`: 대입 묶음 `Publish`의 옛 값 상자(`PublishedAssignments::OldValue` — TextAssignments.h:148-202)와 지금 값을 key로 비교해 추가·변경·제거 key를 명시 집합에 넣는다(3.5절 D16). 편집기 경로 쓰기도 같은 함수를 쓴다(쓰기 전에 `PathDetach`로 옛 값을 뜬다 — key 단위 필드는 참조를 담지 않으므로 상자로 뜰 수 있다).
- **되돌리기** `RevertPrefabOverride(archetype, const PrefabCollectInput&, ObjectHandle node, Span<const Guid> unitPath, Optional<key>, explicit)`: 원형 값(13.7절 4와 같은 조회 — 본문 Record → 노드 기준 Record)을 기준으로 `PlanRevertTo` → `ApplyRevert`(게시된 노드 — setter 필드는 setter, 참조 번호는 원형 local ID → `nodes` handle, 지운 노드면 null). key 되돌리기는 원형에 key가 있으면 그 값을 `PathWrite`·`PathInsertKey`, 없으면 `PathEraseKey`. 명시 집합에서 그 단위·key를 지운다. 구조 필드(setter 없는 ReadOnly — `rootComponent`·부착 부모)·13.4절 Unsupported 단위는 Unsupported·`PrefabOverridePathInvalid`이고 PF5 편집 World 모드(노드 재생성)로 한다. 지운 노드 되살리기·추가 노드 지우기도 PF5다.

### 13.9 오류·진단

- 새 `AssetDiagnosticCode`(AS 4.6절 표 개정): `PrefabOverrideOrphaned`, `PrefabOverrideTypeMismatch`, `PrefabOverrideNeedsReview`, `PrefabAddedNodeParentMissing`, `PrefabNodeNameConflict`, `PrefabReferenceToRemovedNode`, `PrefabRemoveNotAllowed`, `PrefabOverrideLimit`, `PrefabOverridePathInvalid`, `PrefabEditScopeViolation`, `PrefabExternalReference`(이미 있으면 그대로). 이름은 3.11절 그대로다.
- `overrides` 있는 spawn의 실패 원자성은 PF3과 같다(편입 전 실패는 아무것도 남기지 않는다 — 추가 노드 포함). 고아·진단은 편집기 구성에서 실패가 아니다.
- 로그는 영어다. spawn은 진단 수신이 없을 때만 Warning 로그를 항목 종류별 한 줄로 남긴다.

### 13.10 단계·시험

| 단계 | 내용 | 시험 |
|---|---|---|
| PF4a1 | 읽기: `GraphNodeTableEntry::record`, `ObjectRecord.h`(`EncodeObjectRecord`·`FindRecordUnit`·`ReadKeyedEntries`·`RewriteRecordGuids`), `ForEachOverrideUnit`(ObjectRuntime), `AcquireNodeBaseline` | `ObjectRecord_ReferenceNumbersAndSkip`(그래프 본문 노드 Record와 같은 byte 포함), `ObjectRecord_WeakReferenceNumbers`, `ObjectRecord_FindNestedAndKeyedEntries`, `ObjectRecord_RewriteRecordGuidsAllPositions`(중첩 길이·자리 wire·present 손상 포함), `ObjectRecord_DiffBodyUnitsMatchInstance`(차이 저장 본문 → 노드 기준 Record 조회가 인스턴스와 byte 같음 — P4-D2 전제), `ObjectRecord_TransientEventAndExcludedFields`, `NodeBaseline_SubobjectUsesOwnerRecord`, `OverrideSet_ForEachOverrideUnitMatchesAdd` |
| PF4a2 | `ApplyPartialRecord`·`MakeUnitRecord` | `PartialRecord_SingleValueAndMember`, `PartialRecord_AtomicStructWithReference`, `PartialRecord_ArrayOptionalInstancedWhole`, `PartialRecord_RegistryContainerWhole`, `PartialRecord_ReferencesResolved`(null·범위 밖 CorruptData·죽은 weak null·죽은 강한 참조 StaleHandle·다른 Registry WrongContext), `PartialRecord_ValidationFailureLeavesTarget`(한도 CapacityExceeded 포함), `PartialRecord_ApplyAllocationFailureFailsTransaction`, `PartialRecord_MigratesNestedStruct`, `PartialRecord_RejectsOwnedListAndEvent`, `PartialRecord_UnitPathMissingMemberNotFound`, `PartialRecord_CookedSkipsEditorOnlyMembers`(건너뛴 참조는 콜백 없음) |
| PF4b | graph `skipNodes`, 선언 subobject 목록 null 정리(LP9 정리 합침), `AppendToSubobjectList`, WorldBody `skipNodes`·`afterApply` | `ObjectGraph_SkipNodesOuterCascadeOnly`(Required 참조는 null로 남아 `RequiredMissing` 하나, 건너뛰기 진단 없음, 길이 다름·편의 복원 노드 1 InvalidArgument), `ObjectGraph_SkipFirstNodeStaged`(요약 `removed`), `DefaultSubobject_SkipNodesDropsListElement`(목록 null 없음, 선언 subobject 노드 직접 표지 InvalidArgument), `WorldBody_AfterApplyBeforeRequiredCheck`(콜백이 채우면 진단 없음, 실패 전파, 선언 subobject 소유 Actor 삭제는 손상 없이 열림, 선언 Component 직접 표지 InvalidArgument·진단 None), `WorldBody_SkippedComponentLeavesNoNullInList`(편입 null 정리 0개), `ConstructContext_AppendToSubobjectList`(목록 없음·null·Outer 다름·중복 InvalidArgument, 형식 TypeMismatch, 다른 트랜잭션 객체 StaleHandle, transaction이 그 오류로 고정), `GraphSkipUnknown_RemovedTargetDoesNotCascade`(LP9와 함께 — 삭제한 Required 대상은 번지지 않고 RequiredMissing 하나), 기존 LP9 시험 통과 |
| PF4c | `PrefabOverrideSet` 형식·검증·한도·진단 코드 | `PrefabOverrideSet_ValidateRejectsMalformed`(접두 겹침·값/key 공존·부모 순서·종류 칸 포함), `PrefabOverrideSet_LoadPathCorruptPackage`, `PrefabOverrideSet_LimitExceeded`, `PrefabOverrideSet_RoundTripDeterministic` |
| PF4d | override 담은 spawn | `PrefabOverride_AtomicStructAppliedByPathWire`(부분 Record 적용 — 이름은 5.3절 그대로), `PrefabOverride_ArrayOptionalInstancedStructWholeUnit`(참조 담은 값 포함), `PrefabOverride_AddAndRemoveNodes`(추가 노드 클러스터 가입·Remap·선언 subobject 묶기 포함), `PrefabOverride_RemoveFirstRootOfMultiRoot`, `PrefabOverride_RemoveClassSubobjectRejected`, `PrefabOverride_ReferenceToRemovedNodeBecomesNull`, `PrefabOverride_RequiredToRemovedNodeFailsSpawn`, `PrefabOverride_OrphanedEntriesKept`(사라진 노드·경로·타입 불일치·검토 노드·삭제 부분 트리), `PrefabOverride_AddedNodeNameConflictAndMissingParent`, `PrefabOverride_RegistryMapWholeField`(P4-D8), `PrefabOverride_CookedRulesAndEditorOnly`(고아 거부·EditorOnly 경로·EditorOnly 추가 노드·추가 노드 Record와 Atomic struct payload 안 EditorOnly 멤버 건너뛰기), `PrefabOverride_RemoveAllArchetypeRootsKeepsAddedRoot`(P4-D5 루트 규칙), `PrefabOverride_SoftEntityIdToRemovedActorBecomesNull`, `PrefabOverride_FailureLeavesNothing`, `PrefabOverride_BatchPerInstanceSets`(추가 노드 포함 묶음 나누기) |
| PF4e | 수집·명시 집합·key 추출 | `PrefabOverride_UnmodifiedInstanceCollectsEmpty`, `PrefabOverride_SpawnAssignedUnitsNotCollected`(entityGuid·DuplicateTransient·SoftEntityId 정규화·root Transform), `PrefabOverride_FieldValueSurvivesArchetypeChange`, `PrefabOverride_SameValueExplicitOverrideIsKept`, `PrefabOverride_TransformTranslationOnlyFollowsRotation`(root가 아닌 SceneComponent — 최상위 root Transform은 P4-D10으로 PF5), `PrefabOverride_MapKeyAddChangeRemoveExtractedFromPublish`, `PrefabOverride_ArrayHasNoIndexOverride`, `PrefabOverride_OwnedContainerNotOverridable`, `PrefabOverride_EventFieldReported`, `PrefabOverride_ExternalReferenceRejected`, `PrefabOverride_EditScopeViolationReported`, `PrefabOverride_CollectSpawnCollectSameBytes`(수집 → override spawn → 수집이 byte로 같음 — 추가 노드 NodeGuid·추가 Actor `entityGuid`·DuplicateTransient 필드·추가 Actor를 가리키는 `SoftEntityId` 왕복. 이름 충돌 접미가 붙은 경우는 다시 수집하면 접미 이름이 기록되므로 범위 밖 — 결정적이다), `PrefabOverride_NewClassSubobjectUnderArchetypeNodeNotAdded`(원형 저장 뒤 더한 선언 subobject·Runtime 출처·Transient 객체는 추가 노드가 아님), `PrefabOverride_AddedNodeEventFieldReported` |
| PF4f | `PlanRevertTo`(기준 일반화), 되돌리기 | `ClassDefaults_PlanRevertToBaselineRecord`(기존 PlanRevert 시험 통과 포함), `PrefabOverride_RevertRestoresArchetypeValue`(단일 값·struct·단일 값 배열·Map key·참조), `PrefabOverride_RevertSetterReadOnlyField`(`enabled`), `PrefabOverride_RevertStructureFieldUnsupported` |

- 5.3절 PF4 목록 12개는 모두 위에 있다(이름 그대로). 수집 시험은 spawn한 인스턴스를 고친 뒤 수집하고, 같은 원형·고친 원형으로 다시 spawn해 결과를 비교한다(전파 = 새 원형 + 같은 override — 3.7절).
- 시험 fixture는 WorldTestFixtures에 Atomic struct(참조 멤버 포함)·Array·Optional·InstancedStruct·값 Map·Set·`ObjectRefMap`·참조·Event 필드를 가진 Component를 더한다.

### 13.11 의존·순서

PF4a1 → PF4a2 → PF4b → PF4c → PF4d → PF4e → PF4f. PF4d 시험은 손으로 만든 집합을 쓰므로 PF4e 앞에 둔다. 게시된 객체 쓰기(되돌리기)는 PF4f에만 있다.

### 13.12 개정 기록

- 개정 6(2026-12-08): PF4b 구현 반영 — 삭제 Required 참조는 Required 검사의 `RequiredMissing` 진단(spawn hook이 실패로 바꾼다), 선언 subobject 노드 직접 표지 InvalidArgument, `GraphNodeSummary::removed`, 목록 null 정리는 `subobjectListField`만 있는 타입에도 부르고 World `AdoptLevel` 정리는 graph 밖 입력 방어로 남김, `AppendToSubobjectList` 오류 목록(중복·StaleHandle)과 Registry `GetOuterChecked`, WorldBody 타입 표 행 판정 완화.
- 개정 5(2026-12-08): PF4a2 구현 반영 — `ApplyPartialRecord`는 임시 allocator와 `PartialRecordOptions`(한도·정책·hooks)를 받고 staged 판정·schema·버전·Transient·필터 오류를 그래프 로드와 맞춤, 참조는 1단계 콜백 + `AcquireType` 형식 확인 기록·2단계 소비(건너뛰는 값은 콜백 없음, 죽은 weak는 null), 2단계 실패는 트랜잭션 고정, 다른 Registry 대상은 weak도 WrongContext(리뷰), `MakeUnitRecord`는 allocator·`skippedFlags`를 받아 `UnitRecord{skipped, record}`를 돌려줌, 시험 fixture `PartialRecordFixture`(참조 Atomic struct·ObjectRefArray).
- 개정 4(2026-12-08): PF4a1 구현 반영 — 노드 Record는 `ReadGraphNodeTable` 항목의 `record`(함수 하나 더 두지 않음), 단위 조회 API는 `ObjectRecord.h`, `SoftEntityId` 정규화는 Core가 World 타입을 모르므로 인코딩 콜백 대신 Record byte 다시 쓰기(`RewriteRecordGuids`), `EncodeObjectRecord` 옵션(`skipFields`·`events`).
- 개정 3(2026-12-08): 재리뷰 반영 — 추가 노드 Record에도 P4-D10 제외(추가 Actor `entityGuid`·`skippedFlags` 필드·추가 루트 배치·owner)와 staged `entityGuid` = NodeGuid로 SoftEntityId 왕복·Remap 조건 넓힘·삭제 Actor 대상 null, 수집이 원형 노드 아래 새 선언 subobject·Runtime 출처·Transient 객체를 추가 노드로 모으지 않음, Cooked는 payload 안 EditorOnly 멤버를 건너뜀(`skippedFlags`), `AppendToSubobjectList`·추가 Object의 `CreateDeclaredSubobjects`, 루트 규칙 통일(실효 루트 하나 이상), `MakeUnitRecord`가 경로를 먼저 풀어 NotFound, key 단위는 PathKey 정규형 key만, 추가 노드 Event 진단, `PlanRevertTo` Optional은 Unsupported, 왕복 시험 범위, 단위 열거는 ObjectRuntime `ForEachOverrideUnit`.
- 개정 2(2026-12-08): 명세 리뷰 반영 — 적용은 staged 부분 Record(`ApplyPartialRecord` — 분리 상자는 강한 참조를 못 담는다), 되돌리기는 `PlanRevert` 기준 일반화(`PlanRevertTo` — setter 필드는 setter로), 소유 목록은 `subobjectListField`·null 정리는 `RestoreDeclaredSubobjectList`(WorldBody는 World를 못 본다), 선언 subobject 추가 노드 종류, spawn이 정하는 값 제외와 SoftEntityId 정규화(P4-D10), 원형 값 기준은 노드 기준 Record(`AcquireNodeBaseline`), 추가 노드 NodeGuid는 spawn 대응 출력으로 왕복, 첫 루트 삭제 허용과 실효 노드·루트 목록, Event 필드 PF5(P4-D11), cooked 규칙(P4-D12), key 단위는 Set·단일 값 Map(P4-D8), 3.8절 한도 이름·값, 참조 번호 범위·접두 겹침·삭제 부분 트리 항목·issues 규칙, 시험 보강, PF4a를 읽기·적용으로 나눔.
- 개정 1(2026-12-08): 첫 작성 — 결정 P4-D1–D9.
