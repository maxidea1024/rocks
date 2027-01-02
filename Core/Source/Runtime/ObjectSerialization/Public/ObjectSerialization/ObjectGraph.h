#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <Object/FieldCodec.h>
#include <Object/PropertyBagTypes.h>
#include <Serialization/Record.h>

// 객체 그래프 저장·복원이다(graph 형식 3 — Docs/Design/ObjectFoundations.ko.md 5절, 선언 subobject
// 노드는 Docs/Design/Prefab 10.4절). 저장은 호출자가
// 고른 노드 집합(순서 = local ID)을 쓰고, 복원은 단계형(ObjectGraphStage — 검증은 어느 스레드나,
// 생성·적용·Required 검사는 소유 스레드, Commit은 호출자)과 그 위의 편의 API(LoadObjectGraph —
// NodeTable이 있는 그래프를 한 트랜잭션으로 공개)다.
namespace rocks {

// graph 형식 버전이다(Docs/Design/ObjectFoundations.ko.md 5.1절 graph v2). 클래스 기본값 지문은
// 따로 센다(ClassDefaultsFormatVersion).
// 3(2026-11-28 — Docs/Design/Prefab 10.4절): NodeTable 항목 앞에 노드 종류 byte(0 객체, 1 선언
// subobject)를 둔다.
inline constexpr uint32 ObjectGraphFormatVersion = 3;
// 4(2026-12-31 — Docs/Design/PackedStructArray.ko.md 3.3절): 숫자 struct 배열을 묶음
// (WireType::PackedRecords)으로 담은 그래프다. 묶음을 모르는 옛 빌드가 값을 조용히 버리지 않고
// 거부하게 한다. 묶음이 없는 그래프는 3으로 적는다. 읽기는 둘 다 받는다.
inline constexpr uint32 PackedObjectGraphFormatVersion = 4;

// byte 한도는 파일/필드와 migration 결과 누계다. peak RAM은 소유 index·필드 색인·참조 token·output
// 복사도 포함한다. work는 codec의 반복/복사 비용이며 신뢰된 ctor/accessor/migration/hook의 임의
// 코드를 중단하지 않는다. 이 콜백들은 유한 작업만 하고 registry/input/현재 wrapper를 재진입
// 변경하지 않아야 한다.
//
// 기본값의 결과(Docs/Design/ObjectFoundations.ko.md 5.6절·11절 결정 4·5): 값 하나가 64 MiB까지라
// 값 임시 저장의 단일 할당도 64 MiB까지이고, 저장 피크는 필드 writer·Record builder·Build 사본·
// 출력 중 둘이 단계마다 함께 있어 약 2배(약 128 MiB — Record·필드 writer 한도가 남은 파일 byte라
// 노드 Record의 합이 maxBytes로 묶인다, writer 성장 중에는 잠깐 더)에 외부 참조 위치 표(참조
// 하나에 4 byte — 출력 byte와 합쳐 maxBytes 안)다. 로드는 원본을 빌리므로 피크가 staged 값 복사와
// Required 검사 버퍼(Required를 품은 가장 큰 필드 하나의 검사 출력 — 성장 중에는 그 약 2.5배)다.
struct ObjectGraphLimits {
    // 노드 수다(AS export 상한). 저장 집합과 Include가 더한 노드, 복원의 nodeCount에 건다. local
    // ID가 외부 참조 비트(0x80000000)와 겹치지 않게 2^31 − 1 이하여야 한다(넘으면 저장·복원 모두
    // 옵션 오류 InvalidArgument).
    uint32 maxObjects = 4096;
    // 외부 참조 수 상한이다(AS object import 상한): 저장의 서로 다른 외부 대상 수(넘으면
    // CapacityExceeded)와 AssignExternalIndices의 count, 복원의 header externalCount(넘으면
    // CapacityExceeded)에 건다. 외부 번호가 외부 참조 비트와 겹치지 않게 2^31 − 1 이하여야 한다
    // (넘으면 저장·복원 모두 옵션 오류 InvalidArgument).
    uint32 maxExternalReferences = 131072;
    // 원본과 migration 결과를 검증한 TLV 수의 누계다(중첩 struct Record의 TLV 포함). Record 하나를
    // 열 때도 남은 누계를 그 Record의 필드 수 한도로 쓴다(큰 입력이 누계 검사 전에 색인을 할당하지
    // 않게).
    uint32 maxTotalFields = 1024 * 1024;
    // 리플렉션 배열 원소 수의 누계다(Docs/Design/ReflectionFoundations.ko.md 5.5절 — 저장·로드
    // 모두, 원본과 struct 원소 배열 포함). 배열 하나의 원소 수는 따로 MaxArrayElements 이하다.
    // 배열 원소의 강한 참조 token은 non-null 원소마다 하나이므로 원소 참조 token 수의 상한도 이
    // 값이다. 로드 1단계는 struct 원소 목록을 열 때도 남은 누계를 항목 수 한도로 쓴다(색인을
    // 할당하기 전에 같은 CapacityExceeded).
    uint32 maxTotalElements = 4 * 1024 * 1024;
    // 그래프 파일 전체 byte다(AS 비-Bulk 섹션 상한). 저장은 외부 참조 위치 표 메모리(참조 하나에
    // 4 byte)를 출력 byte와 합쳐 이 값과 비교한다.
    usize maxBytes = 64 * 1024 * 1024;
    // 필드 값 하나의 encoded byte 한도다(배열 필드 payload 전체 포함 — 넘으면 CapacityExceeded).
    usize maxValueBytes = 64 * 1024 * 1024;
    // 작업량 상한이다. 기본값은 8 × (maxTotalFields + maxTotalElements + maxBytes)(약 5.8억)로,
    // 바이트·필드·원소 상한을 각각 채운 입력이 기본 한도 안에서 저장·복원된다(11절 결정 5 — 저장은
    // byte당 약 5–7, 복원은 약 6을 청구한다).
    uint64 maxWork = 8 * (uint64{1024 * 1024} + uint64{4 * 1024 * 1024} + uint64{64 * 1024 * 1024});
    usize maxMigrationBytes = 64 * 1024 * 1024;
};

using ObjectGraphMigration = Result<Array<uint8>> (*)(Allocator&, TypeId type, uint32 sourceVersion,
                                                      uint32 targetVersion,
                                                      Span<const uint8> sourceRecord,
                                                      void* user) noexcept;

// 저장 집합 밖 강한 참조의 처리다(Docs/Design/ObjectFoundations.ko.md 5.2·5.3절). 어느 정책이든
// 대상 생존·기대 형식 검사(StaleHandle·Destroyed·TypeMismatch)를 먼저 한다.
//
// weak 참조(WeakObjectRef PROPERTY — 리플렉션 B9d1, Docs/Design/ReflectionExtensions.ko.md 5.1절)는
// 같은 그래프 안만 보존한다: 대상이 null·같은 Registry에서 죽음(StaleHandle·Destroyed)이면 어느
// 정책이든 진단·질의 없이 0이고, 다른 Registry의 handle은 정책·질의 전에 WrongContext로 실패하며,
// 산 대상은 기대 형식 검사(TypeMismatch) 뒤 집합 안이면 local ID다. 집합 밖이면 Reject는
// ExternalReference 진단(value 2) 뒤 0(저장은 성공), Admit은 출현마다(slot 캐시 없이) hook에
// info.weak = true로 물어 Import·Null이면 진단(value 2) 뒤 0·Reject면 진단(value 0) 뒤
// InvalidArgument(외부 참조로 집계하지 않는다), Include는 위치를 기록했다가 모든 노드를 encode한 뒤
// 최종 집합으로 제자리 덮어쓴다(밖이면 0과 기록 순서대로 진단 value 2 — weak는 집합을 넓히지 않고,
// 지연 항목 메모리는 위치 표처럼 maxBytes·작업량에 든다). Admit에 hook이 없거나 hook이 weak에도
// Reject를 고르면(기본 구현) 집합 밖 weak 하나로 저장이 실패하므로 Admit hook은 info.weak에 Null을
// 준다(FieldCodecHooks::AdmitExternalReference 사용 예).
enum class GraphExternalPolicy : uint8 {
    // 저장 집합 밖 참조는 ExternalReference 진단(value 0) 뒤 InvalidArgument다(기본).
    Reject,
    // hooks->AdmitExternalReference가 정한다(hooks가 없으면 Reject): Import면 외부 참조
    // 0x80000000 | slot(slot은 대상의 첫 출현 순 1부터 — 같은 대상은 같은 slot, 두 번째 출현부터는
    // hook을 부르지 않는다)으로 쓰고 값 위치를 기록한다(결과의 Externals·AssignExternalIndices),
    // Null이면 그 위치를 0으로 쓰고 ExternalReference 진단(value 1)을 남기며(Required 위치면 null에
    // Required 규칙 적용), Reject면 진단(value 0) 뒤 InvalidArgument다. 서로 다른 외부 대상이
    // maxExternalReferences를 넘으면 CapacityExceeded다.
    Admit,
    // 저장 집합 끝에 노드로 더한다(발견 순 BFS — 편의 SaveObjectGraph가 쓴다). 더할 대상의 Outer
    // 사슬 중 집합에 없는 조상을 바깥쪽부터 먼저 더한다(조상 순회는 집합 안 조상·기준 Outer(노드
    // 1의 Outer)·Outer 없음에서 멈춘다). 대상이나 그 조상이 기준 Outer·노드 1의 조상이거나, 패키지
    // 정책 Registry에서 대상의 outermost가 노드 1의 것과 다르거나, 노드 1에 기준 Outer가 있는데
    // 사슬이 Outer 없음에 닿으면(다른 트리) ExternalReference 진단 뒤 InvalidArgument다(11절 결정
    // 17).
    Include
};

// 저장 집합 밖 weak 참조의 쓰기 방식이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.4절
// — 에디터 삭제 스냅샷).
//   Default — 위 외부 정책대로다(Reject·Admit은 진단 뒤 0, Include는 지연 덮어쓰기).
//   Import  — null 아닌 weak 값을 모두 import 번호(0x80000000 | slot)로 쓴다. hook에 묻지 않고
//             진단도 내지 않으며 강한 import와 같은 slot 표를 쓴다(한 대상은 번호 하나). 살아 있는
//             대상은 기대 형식을 검사하고 GraphExternal::type이 실제 타입이다. 죽은
//             대상(회수·재사용· 논리 파괴·슬롯 hold의 Held)도 handle 그대로 import하며 type은 빈
//             TypeId(타입 없는 import)다. 집합 안 노드가 죽었으면 지금처럼 0이다. 그 slot을 나중에
//             강한 값이 처음 쓰면 Admit hook 허락을 거친다. externals = Include나 referencesOnly와
//             함께면 InvalidArgument다. Exclude 정책의 저장 불가 대상은 지금처럼 null과 진단이다.
//
// 사용 예(스냅샷 — 집합 밖 Actor를 가리키는 weak를 handle 그대로 남긴다):
//   options.externals = GraphExternalPolicy::Admit;
//   options.weakExternals = GraphWeakExternalPolicy::Import;
enum class GraphWeakExternalPolicy : uint8 {
    Default,
    Import
};

// 저장 불가 객체(클래스 Transient·Deprecated — 상속 포함, 리플렉션 B9h2, Docs/Design/
// ReflectionExtensions.ko.md 9.2절, 생성 출처 Runtime — Docs/Design/Prefab 14.4절, 그리고 Outer
// 사슬에 그런 객체가 있는 객체)의 저장 정책이다.
//   Exclude(기본) — 패키지 저장(UE SavePackage와 같다): 저장 집합에 저장 불가 객체가 있으면
//                   InvalidArgument(호출자가 미리 거른다 — IsUnsaveableObject), 그것을 가리키는
//                   강한·weak 참조는 외부 정책과 무관하게 null로 쓰고 ExternalReference 진단(value
//                   3 = Transient 클래스, 4 = Deprecated 클래스, 5 = 그 밖의 mask 클래스(쿠킹
//                   EditorOnly), 6 = Runtime 출처 — 클래스 이유가 앞선다)을 남긴다(Required 위치면
//                   null에 Required 규칙 — rejectMissingRequired). Include도 그 대상을 집합에 넣지
//                   않는다.
//   Keep           — 스냅샷·undo·Tryout 복제(UE 복제와 같다): 저장 불가 객체도 보통 노드·대상이다.
//
// 사용 예(스냅샷):
//   ObjectGraphSaveOptions options;
//   options.unsaveable = UnsaveablePolicy::Keep;
enum class UnsaveablePolicy : uint8 {
    Exclude,
    Keep
};

// 클래스(상속 포함)가 저장 불가 타입인지다(기본 mask는 Transient·Deprecated — 리플렉션 B9h2,
// 쿠킹 쓰기는 EditorOnly를 더한다 — 에셋 A4e2b). A1 export 집합 구성이 CollectInners 결과를
// 이것으로 거른다(저장 불가 객체의 부분 트리도 뺀다).
inline bool IsUnsaveableType(const TypeLease& type, uint32 mask = UnsaveableTypeFlags) noexcept {
    return (type.Schema().flags & mask) != 0;
}

// 객체 하나가 저장 불가인지다: 클래스가 저장 불가(IsUnsaveableType)이거나 생성 출처가 Runtime
// (Docs/Design/Prefab 14.4절 — 게임 실행 중 만든 Actor·component). Outer 사슬은 보지 않는다 —
// 부분 트리 제외는 호출자가 Outer 순서로 넓힌다(PackageWriter·레벨 저장·원형 수집과 같다).
//
// 인자: type = object의 타입 임대(AcquireType), mask = 클래스 기준 표지(IsUnsaveableType).
// 전제: object는 게시된 객체다(출처는 published 조회 — 공개 전 staged 객체는 클래스가 저장
// 가능하면 오류다). 저장 경로(패키지·레벨·원형)는 게시된 객체만 넘긴다.
// 오류: GetOrigin 실패(StaleHandle·Destroyed·WrongContext — 그대로 돌려준다).
//
// 사용 예(export 집합):
//   auto unsaveable = IsUnsaveableObject(registry, access, inner, lease.Value());
//   if (!unsaveable) { return unsaveable.Error(); }
//   if (unsaveable.Value()) { /* inner와 그 부분 트리를 뺀다 */ }
inline Result<bool> IsUnsaveableObject(const ObjectRegistry& registry,
                                       const ObjectAccessContext& access, ObjectHandle object,
                                       const TypeLease& type,
                                       uint32 mask = UnsaveableTypeFlags) noexcept {
    if (IsUnsaveableType(type, mask)) {
        return Result<bool>::Success(true);
    }

    auto origin = registry.GetOrigin(access, object);
    if (!origin) {
        return Result<bool>::Failure(origin.Error());
    }

    return Result<bool>::Success(origin.Value() == ObjectOrigin::Runtime);
}

class OverrideSet;

// 차이 쓰기의 기준 구성이다(Docs/Design/RuntimeClassMetadata.ko.md '클래스 기본값 구현 명세 —
// A5b'). None은 전부 저장(기본 — 세이브게임·시험·Rockpile 등), Editor·Cooked는 노드마다 그 구체
// 클래스의 기본값 레코드(AcquireClassDefaults의 그 구성)와 같은 값을 쓰지 않는다(override 집합
// 단위는 쓴다). 소유 객체와 함께 저장하는 선언 subobject 노드(종류 1)는 그 구체 클래스 대신 소유
// 클래스의 subobject 기본값 레코드(AcquireSubobjectDefaults — Docs/Design/Prefab 10.6절)를 쓴다.
enum class GraphBaseline : uint8 {
    None,
    Editor,
    Cooked,
};

// 차이 쓰기가 객체의 override 집합을 묻는 곳이다(편집기 패키지 집합이 구현한다 — 없으면 null).
// 저장 중이므로 Registry·집합을 바꾸지 않는다.
class GraphOverrides {
public:
    virtual const OverrideSet* Find(ObjectHandle object) const noexcept = 0;

protected:
    ~GraphOverrides() = default;
};

// 저장 옵션이다. policy.rejectMissingRequired면 Required 참조 null을 RequiredMissing 진단 뒤
// InvalidArgument로 거부하고, policy.excludedFlags의 필드는 저장하지 않는다. hooks는 진단·소프트
// 참조 수집·struct 치환·외부 참조 허락(Admit)을 받는다(없으면 버리고, Admit은 모두 Reject다).
struct ObjectGraphSaveOptions {
    // 저장 불가 객체의 정책이다(기본 Exclude — 패키지 저장, UnsaveablePolicy).
    UnsaveablePolicy unsaveable = UnsaveablePolicy::Exclude;
    // 저장 불가로 보는 클래스 비트다(기본 Transient·Deprecated). 쿠킹 패키지 쓰기는 EditorOnly를
    // 더한다(에셋 A4e2b — UE SavePackage가 쿠킹 때 편집기 전용 객체를 빼는 것과 같다). 그 대상을
    // 가리키는 참조의 ExternalReference 진단 value는 3 = Transient, 4 = Deprecated, 5 = EditorOnly
    // 클래스다(여럿이면 앞의 것). Exclude일 때만 쓴다.
    uint32 unsaveableTypeFlags = UnsaveableTypeFlags;
    ObjectGraphLimits limits;
    FieldEncodePolicy policy;
    FieldCodecHooks* hooks = nullptr;
    GraphExternalPolicy externals = GraphExternalPolicy::Reject;
    // 저장 집합 밖 weak 참조의 쓰기 방식이다(GraphWeakExternalPolicy).
    GraphWeakExternalPolicy weakExternals = GraphWeakExternalPolicy::Default;
    // 참이면 NodeTable(노드마다 타입·Outer·이름)을 쓴다 — 독립 그래프(시험·스냅샷·복제·편의 API).
    // 거짓이면 노드 표는 바깥(A1 패키지의 Exports)이 가진다. NodeTable을 쓰면 모든 노드의 Outer가
    // 그 노드보다 앞의 노드이거나 기준 Outer(노드 1의 Outer — 없으면 Outer 없음)여야 한다(아니면
    // InvalidArgument — 기준 Outer와 다른 집합 밖 Outer, Outer 없음과 기준 Outer의 혼합 포함).
    bool writeNodeTable = false;
    // 선언 subobject 노드의 SubobjectGuid를 받을 배열이다(기본 null —
    // Docs/Design/AssetSystem 5.8절). 노드 표를 바깥이 가지는 저장(writeNodeTable 거짓 — 패키지)이
    // 자기 표에 적을 값이다. 성공하면 결과의 노드 순서로 노드 수만큼 채우고(보통 객체 노드는 0)
    // 실패하면 비운다. writeNodeTable이 거짓이고 이 값도 null이면 소유 객체와 함께 든 선언
    // subobject를 적을 자리가 없으므로 InvalidArgument다. referencesOnly와 함께면
    // InvalidArgument다. 배열은 저장이 끝날 때까지 살아 있어야 한다.
    //
    // 사용 예:
    //   Array<Guid> declared(allocator);
    //   options.declaredSubobjects = &declared;
    //   auto saved = SaveObjectGraphSet(allocator, registry, access, set, options);
    //   // 읽을 때: nodes[i].subobjectId = declared[i];   (GraphNodeDesc)
    Array<Guid>* declaredSubobjects = nullptr;
    // 차이 쓰기 기준 구성과 override 집합이다(A5b). Editor는 policy.excludedFlags에 EditorOnly가
    // 없어야 하고 Cooked는 있어야 하며, 둘 다 policy.includeFlags가 0이어야 한다(아니면
    // InvalidArgument). 레코드가 없는 타입(IncompleteLayout·ManualFields)의 노드는 전부 저장하고,
    // 그 밖의 레코드 실패는 저장 실패다.
    GraphBaseline baseline = GraphBaseline::None;
    const GraphOverrides* overrides = nullptr;
    // 거짓이면 Packed를 지정한 배열도 원소마다 Record로 쓴다(Docs/Design/PackedStructArray.ko.md
    // 2.1절). 옛 본문과 같은 byte를 다시 만들어 견줄 때와 앞뒤 측정에만 끈다.
    bool packStructArrays = true;
    // 참이면 객체 참조를 담을 수 있는 필드만 encode하고 출력 byte를 만들지 않는다(참조 집합만 보는
    // 검사용 — Docs/Design/LevelPackage/02-PackageFormat.ko.md 2.6절 LP3f, World 저장 검증).
    // 방문하는 필드: FieldKind::ObjectReference, 이벤트 필드, 대상 형식(컨테이너면 원소·값, Map은
    // 키도)이 ObjectReference·WeakObjectReference·InstancedStruct·Opaque이거나 그런 멤버를 재귀로
    // 담는 Struct. 건너뛴 필드는 hook(Soft 수집·struct 치환·진단)을 부르지 않는다. 노드 목록·외부
    // 참조 목록·Include·Admit hook·weak 지연·객체 참조 위치의 Required 검사는 보통 저장과 같고(Soft
    // 참조의 Required는 보지 않는다), 결과 byte와 위치 표는 빈다. baseline이 None이 아니거나
    // writeNodeTable이거나 declaredSubobjects를 주면 InvalidArgument다.
    bool referencesOnly = false;
};

// graph Record 안 참조 값(U32 wire)에서 외부 참조를 가르는 비트다. 0은 null, 1..노드 수는 그
// graph의 노드(local ID), GraphExternalReferenceBit | slot(1 ≤ slot ≤ 외부 참조 수)은 외부 참조
// slot이다. 원형 record의 참조를 다른 번호 체계로 옮기는 곳(프리팹 부분 그래프 —
// Docs/Design/Prefab/ 30-Pf8cPartialGraphs.ko.md 16.38.1절 E8)이 RewriteRecordReferences 콜백에서
// 쓴다.
//
// 사용 예:
//   if ((wire & GraphExternalReferenceBit) != 0) {
//       const uint32 slot = wire & ~GraphExternalReferenceBit;   // imports[slot - 1]
//   }
inline constexpr uint32 GraphExternalReferenceBit = 0x80000000u;

// 외부 참조 대상 하나다(저장의 Admit 정책이 Import로 쓴 대상 — slot 순서 = 첫 출현 순,
// Docs/Design/ObjectFoundations.ko.md 5.3절). A1이 ObjectImports·Dependencies를 만든다.
struct GraphExternal {
    ObjectHandle target{};
    // 대상의 실제 등록 타입이다(저장 때 죽은 weak 대상이면 빈 TypeId).
    TypeId type{};
    // 이 대상을 가리키는 참조 값의 수다(배열 원소는 원소마다).
    uint32 occurrences = 0;
    // 모든 출현 위치 유효 플래그의 AND다(예: EditorOnly 위치에서만 쓰였는지 — A1 Dependencies
    // 종류).
    uint32 commonFlags = NumericLimits<uint32>::Max();
    // Required 위치에서 한 번이라도 쓰였는지다(A1 Dependencies.required).
    bool required = false;
    // 모든 출현이 weak 값인지다(GraphWeakExternalPolicy::Import — 출현이 없으면 참). type이 빈
    // TypeId인 import(죽은 weak 대상)는 늘 참이다.
    bool weakOnly = true;
};

namespace graph_detail {
struct SaveResultAccess;
}

// 저장 결과다. 그래프 byte·노드 목록(local ID 순 — Include면 늘어난 집합)·외부 참조 목록(slot 순)과
// 외부 참조 값의 위치 표(참조 하나에 u32 출력 byte offset)를 소유하며 Registry를 참조하지 않는다
// (handle 값만 담는다 — 그 사이 대상이 회수되면 handle은 stale이다). 이동 전용이다. 위치 표 덕에
// 외부 번호를 다시 매겨 제자리로 덮어쓸 수 있다(AssignExternalIndices — 11절 결정 7).
//
// 사용 예(A1 writer — import 순서로 번호를 다시 매긴 뒤 지문을 계산한다):
//   auto saved = SaveObjectGraphSet(allocator, registry, access, exports.View(), options);
//   if (!saved) {
//       return Result<void>::Failure(saved.Error());
//   }
//
//   // Externals()로 ObjectImports를 (assetId, 객체 경로) 순으로 정렬하고 outer import를 더해
//   // indexBySlot(slot k → import 번호)과 import 수 count를 만든다
//   if (auto assigned = saved.Value().AssignExternalIndices(indexBySlot.View(), count); !assigned)
//   {
//       return assigned;
//   }
//
//   Array<uint8> bytes = saved.Value().TakeBytes(); // CRC·SHA-256은 이 byte로 계산한다
class ROCKS_OBJECTSERIALIZATION_API ObjectGraphSaveResult {
public:
    ObjectGraphSaveResult(ObjectGraphSaveResult&&) noexcept = default;
    ObjectGraphSaveResult& operator=(ObjectGraphSaveResult&&) noexcept = default;
    ObjectGraphSaveResult(const ObjectGraphSaveResult&) = delete;
    ObjectGraphSaveResult& operator=(const ObjectGraphSaveResult&) = delete;

    // 그래프 byte다(TakeBytes 뒤에는 비어 있다). 결과가 살아 있는 동안 유효하다.
    Span<const uint8> Bytes() const noexcept {
        return bytes_.View();
    }

    // 그래프 byte의 소유권을 넘긴다(저장에 준 allocator를 빌린다). 이후 Bytes()는 비어 있고
    // AssignExternalIndices는 InvalidArgument다(노드·외부 참조 목록은 남는다). 재배정을 더 할 수
    // 없으므로 위치 표와 역표를 이때 반환한다.
    Array<uint8> TakeBytes() noexcept {
        positions_.Empty();
        slotByIndex_.Empty();
        return Move(bytes_);
    }

    // 노드 handle이다(local ID − 1 위치).
    Span<const ObjectHandle> Nodes() const noexcept {
        return nodes_.View();
    }

    // 외부 참조 대상이다(slot − 1 위치, slot = 첫 출현 순). Admit 정책이 아니면 비어 있다. 결과가
    // 살아 있는 동안 유효하다.
    Span<const GraphExternal> Externals() const noexcept {
        return externals_.View();
    }

    // slot k의 모든 참조 값을 0x80000000 | indexBySlot[k − 1]로 제자리에서 바꾸고 header
    // externalCount를 count로 쓴다(Docs/Design/ObjectFoundations.ko.md 5.3절). count는 slot 수보다
    // 클 수 있다(A1의 outer import — 어떤 참조도 가리키지 않는 번호). 다시 불러도 된다(지금
    // 번호에서 새 번호로 바꾼다). CRC·SHA-256 같은 바이트 지문은 이 호출 뒤에 계산한다(A1 5.5 저장
    // 순서).
    //
    // 인자: indexBySlot(크기 = Externals().Size(), 1..count의 서로 다른 값), count(header
    // externalCount — 복원의 importTypes 크기).
    //
    // 순서와 오류(실패하면 byte·번호는 그대로다): TakeBytes 뒤·indexBySlot 크기가 slot 수와 다름
    // InvalidArgument → count가 maxExternalReferences(저장 옵션의 값) 초과 CapacityExceeded → 검사
    // 표 할당 OutOfMemory → 값이 0·count 초과·중복 InvalidArgument. 작업량은 위치 수 + slot 수 +
    // count(역표 초기화)에 선형이다(그래프 예산 밖 — 저장이 끝난 뒤다).
    Result<void> AssignExternalIndices(Span<const uint32> indexBySlot, uint32 count) noexcept;

private:
    friend struct graph_detail::SaveResultAccess;

    ObjectGraphSaveResult(Array<uint8>&& bytes, Array<ObjectHandle>&& nodes,
                          Array<GraphExternal>&& externals, Array<uint32>&& positions,
                          uint32 maxExternalReferences) noexcept
        : bytes_(Move(bytes)), nodes_(Move(nodes)), externals_(Move(externals)),
          positions_(Move(positions)), slotByIndex_(externals_.GetAllocator()),
          maxExternalReferences_(maxExternalReferences) {
    }

    Array<uint8> bytes_;
    Array<ObjectHandle> nodes_;
    Array<GraphExternal> externals_;
    // 외부 참조 값(u32)의 출력 byte offset이다(출현 순 — 값의 slot은 그 자리 값에서 읽는다).
    Array<uint32> positions_;
    // 마지막 AssignExternalIndices의 역표(외부 번호 − 1 → slot, 0 = slot 없음)다. 비어 있으면
    // 아직 재배정하지 않아 외부 번호가 곧 slot이다.
    Array<uint32> slotByIndex_;
    uint32 maxExternalReferences_ = 0;
};

// 저장 집합을 graph v2로 쓴다(Docs/Design/ObjectFoundations.ko.md 5.1·5.2절). nodes가 저장 집합이고
// 순서가 local ID다(1부터). 각 노드는 이 Registry의 생존 객체이고 서로 달라야 한다. 저장 집합은
// 참조 순회가 아니라 호출자가 정하므로 어느 노드에서도 닿지 않는 노드(고아)도 쓴다. 소유 스레드
// 전용이다. 노드마다 encode 동안 고정(PinForEncode)하고 첫 노드의 Borrow를 저장 끝까지 쥐어 GC
// slice를 막는다. caller/allocator/accessor/hook callback도 실행 동안 그래프를 변경하지 않는다.
// 마지막에 모든 노드와 외부 참조 대상(weak 전용 import는 빼고 — 죽어도 된다)의 생존을 다시 확인한
// 뒤 결과를 게시한다. 주소/registry
// domain/slot/generation은 파일에 저장하지 않는다(참조는 U32 — 0 = null, 1..노드 수 = local ID,
// 0x80000000 | i = 외부 참조 i).
//
// 필드마다 등록된 codec(RuntimeFieldOps::encode)이 값을 쓴다. completeFieldLayout 또는
// ancestorFieldLayout(native 파생 — 조상 필드만 쓴다)이 true(상속 필드 포함)이고 GUID별 1:1 codec이
// 있어야 한다 — 아니면 Unsupported다. C++에서 직접 넣은 잘못된 값(미선언 enum, 소프트
// 참조 규칙 위반)은 InvalidArgument다. 배열 필드의 원소 수가 필드 maxElements를 넘으면 그 배열
// 필드 경로의 ArrayTooLong 진단(value = 원소 수)을 hooks에 보고한 뒤 CapacityExceeded다. encoded
// payload가 maxValueBytes를 넘거나 원소 누계가 maxTotalElements를 넘어도 CapacityExceeded다.
//
// 오류 순서(5.7절): 옵션(maxObjects·maxExternalReferences가 2^31 − 1 초과 InvalidArgument) →
// 입력(노드 0개·null handle InvalidArgument → 개수 maxObjects 초과 CapacityExceeded → 중복
// InvalidArgument) → 접근·생존(첫 노드 Borrow·노드마다 AcquireType — WrongThread·WrongContext·
// StaleHandle·Destroyed) → 배치(ValidateLayout Unsupported) → 노드 encode(필드 wire TypeMismatch,
// Required InvalidArgument, ArrayTooLong CapacityExceeded, 값 InvalidArgument·Overflow, 바이트
// 상한 CapacityExceeded — 노드마다 남은 파일 byte와 외부 참조 위치 표로 누계 검사) 안의 참조(대상
// 생존 → 기대 형식 TypeMismatch → 집합 밖 정책: Reject·Include 거부 조건·Admit hook의 Reject
// InvalidArgument(hook 실패는 그 오류, Null은 진단 뒤 null — Required 위치면 Required 규칙),
// 서로 다른 외부 대상 수 CapacityExceeded, Include의 노드 수 CapacityExceeded, 외부 참조를
// 직렬화기가 준 필드 writer 밖에 씀 InvalidArgument, 위치 표 포함 바이트 상한 CapacityExceeded)
// → NodeTable(Outer 순서·기준 Outer 불일치·혼합 InvalidArgument — 모든 노드를 encode한 뒤) →
// 마지막 생존 재확인(노드·weak 전용이 아닌 외부 참조 대상 — StaleHandle·Destroyed). 할당 실패는
// OutOfMemory다.
//
// 사용 예(패키지의 export 집합 — A1 writer, 다른 패키지 객체는 외부 참조):
//   Array<ObjectHandle> exports(allocator);
//   // CollectInners(DepthFirst)로 대표 에셋과 그 아래 객체를 Outer가 앞서는 순서로 모은다
//   ObjectGraphSaveOptions options;
//   options.externals = GraphExternalPolicy::Admit;
//   options.hooks = &writerHooks; // AdmitExternalReference: 다른 패키지면 Import
//   auto saved = SaveObjectGraphSet(allocator, registry, access, exports.View(), options);
ROCKS_OBJECTSERIALIZATION_API Result<ObjectGraphSaveResult>
SaveObjectGraphSet(Allocator&, ObjectRegistry&, const ObjectAccessContext&,
                   Span<const ObjectHandle> nodes, ObjectGraphSaveOptions = {}) noexcept;

// 편의 저장이다. root에서 영속 강한 참조로 닿는 객체를 발견 순(metadata 필드 순 BFS)으로 모아
// NodeTable과 함께 쓴다(options의 externals를 Include로, writeNodeTable을 참으로 바꿔
// SaveObjectGraphSet({root})를 부른다). 같은 입력은 같은 byte다. root는 노드 1이고 root의 Outer는
// 기준 Outer가 된다(노드로 넣지 않는다 — NodeTable의 BaseOuter 비트). 결과 buffer만 소유하며
// allocator는 결과 Array보다 오래 살아야 한다. 오류는 SaveObjectGraphSet과 같다.
//
// 사용 예:
//   auto bytes = SaveObjectGraph(allocator, registry, access, level);
//   if (!bytes) {
//       return Result<void>::Failure(bytes.Error());
//   }
ROCKS_OBJECTSERIALIZATION_API Result<Array<uint8>>
SaveObjectGraph(Allocator&, ObjectRegistry&, const ObjectAccessContext&, ObjectHandle root,
                ObjectGraphSaveOptions = {}) noexcept;

// 만들지 않은 노드나 null import를 가리켜 비운 참조 하나다
// (ObjectGraphLoadOptions::droppedReference).
struct GraphDroppedReference {
    // 참조를 담은 노드의 위치(local ID − 1)와 그 안의 경로다. 경로는 부르는 동안만 유효하다. Map
    // 항목과 Set 원소는 FieldDiagnostic처럼 삽입 순번 Index다.
    uint32 objectIndex = 0;
    Span<const PathStep> path{};
    // 가리키던 것이다. external이면 외부 참조 번호(1부터)이고, 아니면 노드의 위치(local ID − 1)다.
    uint32 target = 0;
    bool external = false;
    bool weak = false;
};

// 되살리는 동안 대상이 아직 살아 있지 않아 잇지 못한 이벤트 연결 하나다
// (ObjectGraphLoadOptions::deferredEvents가 모으고 BindDeferredEvents가 잇는다).
struct GraphDeferredEvent {
    ObjectHandle publisher{};
    // publisher의 이벤트 필드다.
    Guid field{};
    ObjectHandle target{};
    Guid functionId{};
};

// 복원 옵션이다. limits·policy·migrate·migrateStruct·migrationUser·hooks는 단계형 복원
// (ObjectGraphStage)과 편의 복원(LoadObjectGraph)이 같이 쓰고, baseOuter·imports·prepare·
// prepareUser·worldOnlyCreationKey는 편의 복원 전용이다(단계형 복원은 무시한다 — 기준 Outer는
// CreateObjects 인자, 외부 참조 대상은 ObjectGraphInput::importTypes와 ApplyFields 인자, prepare는
// 호출자가 Commit 전에 직접 한다).
struct ObjectGraphLoadOptions {
    ObjectGraphLimits limits;
    // Commit 뒤 바인딩 단계가 함수 없음·서명 다름 이벤트 바인딩을 미해결 레코드로 보존할지다
    // (Docs/Design/EventReflection.ko.md ED24 — 에디터 로드는 켜서 다시 저장할 때 잃지 않고, 게임은
    // 끄고 버린다. 보존하면 EventBindingUnresolved, 버리면 EventBindingDropped 진단이다).
    bool keepUnresolvedEventBindings = false;
    // 선택 — 대상이 아직 살아 있지 않은 이벤트 바인딩을 버리지 않고 여기에 더한다(Docs/Design/
    // RocksStrata/59-ActorDuplicate.ko.md 59.4절 — 서로 가리키는 객체를 그래프 하나씩 되살릴 때).
    // 모두 되살린 뒤 BindDeferredEvents로 잇는다. 한 이벤트 필드의 연결을 하나 미루면 그 필드의 뒤
    // 연결도 미룬다(부르는 차례가 바뀌지 않는다). 더하지 못하면(할당 실패) 버리고 진단한다.
    // null이면 미루지 않는다.
    Array<GraphDeferredEvent>* deferredEvents = nullptr;
    // 참이면 1단계가 노드를 건너뛴다(Docs/Design/LevelPackage 2.5절 LP9 — UE가 모르는 Actor를
    // 경고와 함께 빼고 여는 것): 등록되지 않은 타입의 객체 노드, Outer 사슬에 건너뛴 노드가 있는
    // 노드(선언 subobject 노드 포함), 참조 위치 자체가 Required 단일 필드·struct
    // 멤버(ObjectRefArray 원소·ObjectRefMap 값·Optional이 아님 — 배열 원소 struct·InstancedStruct
    // 안의 Required 멤버는 단일이다)이고 그 대상이 건너뛴 노드인 노드(고정점 — 노드 순서로 되풀이,
    // 그 노드가 선언 subobject 노드면 소유 노드를 건너뛴다 — subobject만 뺄 수 없다). 건너뛴 노드는
    // 만들지 않고 (미등록 타입은 Record도 해석하지 않는다) 노드마다 hooks 진단 UnknownNodeSkipped를
    // 한 번 낸다(1단계 hook — Validate 스레드). 그 노드를 가리키는 값(컨테이너 원소·Required 아닌
    // 단일 참조·weak)은 null로 적용하고 기대 형식을 검사하지 않는다 — 컨테이너의 null 정리는 소비자
    // 몫이다(World AdoptLevel). 대상이 건너뛴 노드인 이벤트 바인딩은 진단 없이 버린다(null 대상
    // 규칙). 노드 1을 건너뛰어야 하면 NotFound다. hooks 없이 켜면 InvalidArgument다(진단 없이
    // 버리지 않는다). 거짓(기본)이면 미등록 타입은 지금처럼 NotFound다. 건너뛴 노드를 거쳐야만 닿는
    // 노드는 건너뛰지 않는다(단계형 복원은 고아로 만든다, 편의 복원은 도달 검사가 거부한다).
    // 처음부터 건너뛴 노드(미등록 타입·Outer)는 1단계 집계(외부 참조 쓰임·Soft 수집·Name)에 들지
    // 않지만, 고정점에서 늦게 건너뛴 노드는 이미 1단계를 거쳐 그 집계와 hook 호출이 남는다(외부
    // 참조가 있는 패키지 로드는 이 옵션을 켜지 않는다). 2a 뒤 Nodes()의 건너뛴 노드 자리는 null
    // handle이다(prepare도 같다).
    bool skipUnknownNodeTypes = false;
    // 건너뛸 노드 표지다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.5절 — 프리팹 노드 삭제 P4-D5).
    // local ID − 1 위치의 값이 0이 아니면 그 노드와 Outer 사슬에 그것이 있는 노드(선언 subobject
    // 노드 포함)를 만들지 않는다. skipUnknownNodeTypes와 달리 Required 참조로 번지지 않는다(그
    // 노드를 Required로 가리키는 값은 null로 남아 Required 검사가 RequiredMissing으로 진단한다 —
    // 호출자 hook이 실패로 바꿀 수 있다). 건너뛴 노드를 가리키는 값은 null이고(기대 형식 검사 없음)
    // 진단은 내지 않는다(호출자가 스스로 센다). 2a 뒤 Nodes()의 그 자리는 null handle이다. 비면
    // 끈다. 길이가 노드 수와 다르거나, 선언 subobject 노드를 직접 표지하면(소유 객체가 늘 만든다)
    // InvalidArgument다. 편의 복원(LoadObjectGraph)에서 노드 1 표지는 InvalidArgument이고 단계형
    // 복원은 허용한다. skipUnknownNodeTypes와 함께면 합집합이다(삭제한 노드는 LP9 Required 번짐의
    // 원인이 되지 않는다). hooks가 없으면 Required 검사를 하지 않으므로 삭제 노드를 가리키던
    // Required 값은 진단도 거부도 없이 null로 남는다(거부가 필요하면 hook을 준다). 편의 복원에서
    // 삭제한 노드를 거쳐야만 닿던 노드는 고아라 도달 검사가 CorruptData로 거부하고, 단계형 복원은
    // 그 노드를 고아로 만든다(호출자가 함께 표지한다). 로드 동안 유효해야 한다.
    //
    // 사용 예(노드 3과 그 Outer 자손을 만들지 않는다):
    //   uint8 skip[NodeCount] = {};
    //   skip[2] = 1;
    //   options.skipNodes = skip;
    Span<const uint8> skipNodes{};
    // 참이면 소유 클래스의 선언 표에서 사라진 선언 subobject 노드와 그 Outer 자손을 만들지 않는다
    // (Docs/Design/Prefab/39-VanishedSubobjects.ko.md 16.46.3절). 저장하거나 담은 뒤 클래스가 그
    // 부분을 잃었을 수 있다. 그 노드를 가리키는 값은 null이 되고 나머지는 그대로 만들어진다
    // (skipNodes의 노드와 같은 규칙). hooks가 있으면 사라진 노드마다 진단 UnknownNodeSkipped를 이유
    // UnknownNodeSkippedSubobject로 한 번 낸다. 거짓이면 그런 그래프는 InvalidArgument다.
    bool skipMissingSubobjects = false;
    // 미선언 enum·높은 버전·모르는 필드의 처리와 이 데이터에 없어야 하는 플래그(excludedFlags —
    // 쿠킹 로드의 EditorOnly, 있으면 InvalidArgument)다(기본은 미선언 enum·높은 버전 거부, 모르는
    // 필드는 진단 후 건너뛰기). Record에 없는 필드·멤버는 정책이 아니라 형식 규칙으로 기준
    // 값(생성자 값)을 유지한다. ReportAndDefault·LoadNewerSkippingUnknown은 hooks가 있어야
    // 한다(없으면 InvalidArgument — 진단 없이 값을 바꾸지 않는다). skippedFlags의 필드·멤버는
    // 검증만 하고 적용하지 않으며(그 참조는 간선이 아니다 — 편의 복원의 도달 검사에서 그 참조로만
    // 닿는 노드는 도달하지 못한 노드다) excludedFlags·includeFlags와 겹치면 InvalidArgument다.
    FieldDecodePolicy policy;
    // 클래스 노드의 옛 버전을 올리는 override다(시험·도구용 — type 인자가 노드 TypeId). 저장
    // 버전이 현재보다 낮을 때만 한 번 호출한다(높으면 policy.newerVersion). Unsupported를
    // 돌려주거나 없으면 타입이 등록한 마이그레이션(RuntimeTypeOps.migrate)을 쓰고, 둘 다 없으면 그
    // 로드는 Unsupported다(다른 오류는 그대로 실패 — Docs/Design/Prefab/27-Pf7g0ClassMigrate.ko.md
    // G5). callback은 전달 allocator로 소유 결과를 반환해야 한다. 반환 record도 현재 schema/
    // version/TLV/값 폭으로 다시 검증한다. callback 자체는 신뢰 경계다.
    ObjectGraphMigration migrate = nullptr;
    // struct의 옛 버전을 올리는 override다(시험·도구용 — type 인자가 struct ID). Unsupported를
    // 돌려주거나 없으면 타입이 등록한 마이그레이션(RuntimeStructOps.migrate)을 쓰고, 둘 다 없으면
    // 그 로드는 Unsupported다. 결과는 정확히 현재 버전이어야 한다.
    ObjectGraphMigration migrateStruct = nullptr;
    void* migrationUser = nullptr;
    // 진단·소프트 참조 수집을 받는다(RequiredMissing은 적용 뒤 Required 검사에서 한 번, 그 밖은
    // 1단계에서 한 번). 실패하면 복원이 실패한다(Required 검사의 실패는 rollback — 객체를 공개하지
    // 않는다). 없으면 Required 검사를 하지 않는다(진단을 받을 곳이 없다). 단계형 복원에서 1단계
    // hook은 Validate를 부른 스레드에서, RequiredMissing은 소유 스레드(CheckRequired)에서 불린다
    // (ObjectGraphStage 주석의 스레드 계약).
    FieldCodecHooks* hooks = nullptr;
    // 선택 — 필드를 적용하다가 참조를 비울 때마다 부른다. 대상이 skipNodes나 skipUnknownNodeTypes로
    // 만들지 않은 노드이거나 null handle import인 참조다. 저장된 값이 처음부터 null인 것은 부르지
    // 않는다. 실패하면 그 오류로 복원이 실패한다. 소유 스레드에서 부르고, 안에서 Registry를 바꾸지
    // 않는다. null이면 경로를 만드는 비용도 없다.
    Result<void> (*droppedReference)(const GraphDroppedReference& dropped,
                                     void* user) noexcept = nullptr;
    void* droppedReferenceUser = nullptr;
    // 편의 복원 전용: BaseOuter 비트가 있는 그래프의 기준 Outer다(생존 객체 — outer 0 노드의
    // Outer가 된다). null이면 BaseOuter 비트가 없는 그래프여야 한다(비트와 다르면 InvalidArgument).
    ObjectHandle baseOuter{};
    // 편의 복원이 만드는 트랜잭션이 낼 WorldOnly 생성 키다(RegistryPolicy::worldOnlyCreationKey —
    // World registry로 읽을 때 World가 준 키). 단계형 복원은 호출자 트랜잭션의 키를 쓴다. 1단계
    // 노드 검사는 키를 판정하지 않는다(키는 파일이 아니라 호출 문맥의 속성).
    const void* worldOnlyCreationKey = nullptr;
    // 편의 복원 전용: 외부 참조 대상이다(i − 1 위치가 외부 참조 i — 크기는 그래프 header의
    // externalCount와 같아야 한다, 아니면 InvalidArgument). 생존 객체여야 하고(아니면
    // StaleHandle — 파괴 요청 대상 포함, 예외로 weak 값만 쓰는 대상은 이 Registry의 죽은 handle도
    // 받아 그대로 쓴다 — 타입 없는 import) 선언 타입은 대상의 실제 타입이다(단계형 입력의
    // importTypes를 이것으로 만들고, 1단계가 기록한 기대 형식을 생성자 전에 실제 타입으로
    // 판정한다). 배열은 호출 동안 유효해야 한다.
    Span<const ObjectHandle> imports;
    // 편의 복원 전용, 선택: imports와 같은 크기의 타입이다(아니면 InvalidArgument). null인 import를
    // 받게 한다. 그 참조는 null로 읽는다. 강한 값이 쓰는 import면 찍을 때의 타입을 줘야 하고(필드와
    // 맞는지 본다), weak만 쓰면 비워도 된다. null이 아닌 import의 자리는 보지 않는다. 없으면 null
    // import는 오류다.
    Span<const TypeId> importTypes;
    // 편의 복원 전용: 붙잡힌 슬롯 묶음이다(ConstructionContext::ReviveFrom — Docs/Design/
    // RocksStrata/17-StructuralChanges.ko.md 17.4절). (Outer, 이름)이 묶음 항목과 같은 노드는 그
    // 슬롯에 같은 handle로 되살아난다. 복원 동안 살아 있어야 한다. 다른 Registry의 묶음은
    // InvalidArgument다.
    const ObjectSlotHold* revive = nullptr;
    // 편의 복원 전용: 적용·Required 진단 뒤, Commit 전에 부른다(AS 6.1 prepare — Transient 필드·
    // AssetId 설정). nodes는 노드 handle(local ID − 1 위치, 호출 동안 유효)이다. 실패하면 그 오류로
    // rollback한다.
    // staged 객체만 바꾸고(Registry의 다른 객체를 바꾸지 않는다) 도달성을 깨지 않는다 — 노드 1에서
    // 닿게 하는 staged 참조를 끊지 않고 그 트랜잭션의 Commit·Rollback을 부르지 않는다(도달 검사는
    // 1단계에 끝났으므로 끊긴 노드는 다음 GC가 회수한다).
    Result<void> (*prepare)(ConstructionContext&, Span<const ObjectHandle> nodes,
                            void* user) noexcept = nullptr;
    void* prepareUser = nullptr;
};

// 단계형 복원의 노드 설명 하나다(A1이 패키지 Exports 표에서 만든다 — NodeTable이 없는 그래프의
// 노드 표, Docs/Design/ObjectFoundations.ko.md 5.4절).
struct GraphNodeDesc {
    // 노드 객체의 등록 타입이다(0이면 InvalidArgument). 노드 Record의 schema와 같아야 한다.
    // 선언 subobject 노드(subobjectId가 0이 아님)에서는 저장한 타입이고 만들 타입은 소유 타입의
    // 표가 정한다.
    TypeId type{};
    // 0 = 그래프 밖(hasBase면 기준 Outer, 아니면 Outer 없음 — AS 5.1 Exports outerIndex 0과 같다),
    // 1..자기 번호 − 1 = 노드(Outer가 Inner보다 앞이다).
    uint32 outer = 0;
    // 이름이다(빈 문자열은 이름 없음 또는 대표 자식 — 1.1절 규칙). byte는 Stage 수명 동안 유효해야
    // 한다(Stage가 빌린다). 선언 subobject 노드에서는 저장한 이름이고 쓰지 않는다(소유 필드의 도구
    // 이름을 쓴다).
    StringView name{};
    // 0이 아니면 소유 노드(outer)가 만드는 선언 subobject의 SubobjectGuid다(저장의
    // ObjectGraphSaveOptions::declaredSubobjects가 낸 값 — Docs/Design/AssetSystem 5.8절).
    // NodeTable의 선언 subobject 노드와 같이 새 객체를 만들지 않고 소유 노드가 만든 객체에 묶는다.
    // outer가 0이거나 앞의 보통 객체 노드가 아니거나 type이 Record 헤더의 타입과 다르면
    // CorruptData, 소유 타입의 표에 없으면 InvalidArgument다(먼저 가리려면 소유 타입의
    // TypeSchema::subobjects를 본다).
    Guid subobjectId{};
};

// 단계형 복원 입력이다(ObjectGraphStage::Validate 인자).
struct ObjectGraphInput {
    // graph v2 byte다. Stage 수명 동안 유효하고 불변이어야 한다(ApplyFields가 1단계의 필드 view로
    // 다시 읽는다 — 복원한 객체는 빌리지 않는다).
    Span<const uint8> bytes;
    // 노드 표다(local ID − 1 위치, 크기 = nodeCount). 비면 그래프의 NodeTable을 쓴다(둘 다 있거나
    // 둘 다 없으면 InvalidArgument). 배열은 Validate 동안, 이름 byte는 Stage 수명 동안 유효해야
    // 한다.
    Span<const GraphNodeDesc> nodes;
    // outer 0 노드의 Outer가 기준 Outer인지다. NodeTable이면 BaseOuter 비트와 같아야 하고(아니면
    // InvalidArgument), CreateObjects의 baseOuter 유무와도 같아야 한다.
    bool hasBase = false;
    // 기준 Outer의 요약이다(hasBase일 때만 쓴다 — 이미 있는 객체면 DescribeOuter 결과, 곧 만들
    // 패키지면 OuterSummary::ForNewOutermost(true)). 1단계 정체성 규칙의 입력이고 CreateObjects가
    // 실제 기준 Outer의 isOutermost·outermostIsPackage·pathBytes와 대조한다. pathBytes가
    // MaxObjectPathBytes를 넘으면 InvalidArgument다. 1단계는 이 요약의 type(Within 판정의 Outer
    // 타입 — 리플렉션 B9h2)을 읽지 않는다(Registry slot을 가리킬 수 있다) — 기준 Outer 노드의
    // Within은 CreateObjects(2a)가 실제 요약으로 판정한다.
    OuterSummary base;
    // 외부 참조 i의 선언 타입이다(i − 1 위치, 크기 = 그래프 header의 externalCount — A1은
    // ObjectImports의 typeId). 크기가 다르면 InvalidArgument, 등록 클래스가 아니면
    // NotFound·TypeMismatch다. 빈 TypeId는 타입 없는 import다(죽은 weak 대상 —
    // GraphWeakExternalPolicy::Import): weak 값만 쓸 수 있고(강한 값이 쓰면 StaleHandle) 선언 타입
    // 양립을 보지 않는다. ApplyFields는 weak 값만 쓰는 import에 살아 있지 않은 이 Registry의
    // handle(슬롯 hold의 Held 포함)도 받아 그대로 쓴다. 1단계는 외부 참조 위치의 기대 형식과
    // 양립하는지만 보고(한쪽이 다른 쪽의 native 파생), ApplyFields가 실제 대상이 선언 타입의
    // 파생인지와 기록한 기대 형식을 만족하는지를 판정한다. 배열은 Validate 동안 유효해야 한다.
    Span<const TypeId> importTypes;
    // 선택 — NodeTable의 기준 Outer 바로 아래 노드(outer 0)에 쓸 이름이다(노드 순서). 표의 이름
    // 대신 쓴다. 같은 Outer 안에 복제할 때 원래 이름이 이미 쓰이므로 새 이름을 준다(Docs/Design/
    // RocksStrata/62-ComponentDuplicate.ko.md STD443). 그 아래 노드의 이름은 그대로다. 비지 않은데
    // NodeTable이 없거나 hasBase가 아니거나 수가 outer 0 노드 수와 다르면 InvalidArgument다. 배열은
    // Validate 동안, 이름 byte는 Stage 수명 동안 유효해야 한다(Stage가 빌린다).
    //
    // 사용 예:
    //   const StringView names[] = {"Light_2"};
    //   input.hasBase = true;
    //   input.baseNames = names;
    Span<const StringView> baseNames{};
};

// Validate가 읽은 노드 하나의 요약이다(레벨 본문 타입 표 — Docs/Design/LevelPackage/
// 02-PackageFormat.ko.md 2.5절).
struct GraphNodeSummary {
    // 노드 객체의 타입이다(선언 subobject 노드는 소유 타입 표 항목의 subobject 타입).
    TypeId type{};
    // 0 = 그래프 밖, 1..자기 번호 − 1 = 노드(선언 subobject 노드는 소유 노드).
    uint32 outer = 0;
    // 선언 subobject 노드(graph 형식 3 종류 1)인지와 그 SubobjectGuid다.
    bool declaredSubobject = false;
    Guid subobjectId{};
    // Record를 저장한 타입이다. 저장한 뒤 소유 클래스의 SubobjectClass 교체가 바뀌었거나 저장한
    // 클래스가 등록되지 않은 선언 subobject 노드만 type과 다르다(Docs/Design/Prefab 16.40.5절).
    // 저장할 때 만든 타입 표는 이 타입으로 찾는다.
    TypeId recordType{};
    // Record 저장 버전이다(recordType 기준 — 그 타입이 등록되지 않았어도 Record header의 값이다).
    // 건너뛴 노드(skipped)는 0이다.
    uint32 version = 0;
    // 1단계가 건너뛴 노드인지다(skipUnknownNodeTypes·skipNodes — 객체를 만들지 않는다).
    bool skipped = false;
    // skipNodes나 skipMissingSubobjects로 건너뛴 노드인지다(그 노드와 Outer 자손 — skipped도
    // 참이다).
    bool removed = false;
    // 소유 클래스가 더는 선언하지 않는 선언 subobject 노드인지다(skipMissingSubobjects — removed도
    // 참이다). 그 Outer 자손은 거짓이다. type은 비어 있고 version은 0이다.
    bool vanished = false;
    // 이 노드 값 중 removed 노드를 가리키는 노드 참조 값 수다(배열 원소는 원소마다, 약한 참조
    // 포함 — 그 값은 null로 쓴다). 건너뛴 노드·삭제 표지 없는 Stage는 0이다. 프리팹 spawn이 삭제
    // 노드 참조 진단을 낸다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.6.2절).
    uint32 removedReferences = 0;
};

// 외부 참조 하나의 쓰임이다(1단계가 그래프 안 외부 참조 값으로 모은다 — 저장의 GraphExternal과 같은
// 집계 규칙, A1 Dependencies 대조용).
struct GraphExternalUse {
    // 이 외부 참조를 가리키는 non-null 참조 값의 수다(배열 원소는 원소마다, 0이면 쓰이지 않는 번호
    // — A1의 outer import 등).
    uint32 occurrences = 0;
    // 모든 출현 위치 유효 플래그의 AND다(출현이 없으면 모든 비트).
    uint32 commonFlags = NumericLimits<uint32>::Max();
    // Required 위치에서 한 번이라도 쓰였는지다.
    bool required = false;
    // 모든 출현이 weak 값인지다(출현이 없으면 참). weak 전용 import는 살아 있지 않은 handle도
    // 받는다(ApplyFields — 그 handle을 그대로 쓴다).
    bool weakOnly = true;
};

namespace graph_detail {
struct StageData;
struct StageAccess;
} // namespace graph_detail

// 단계형 그래프 복원이다(Docs/Design/ObjectFoundations.ko.md 5.4절 — A1 SCC 로드의 allocate-all →
// deserialize-all → fixup-all → publish와 worker 해석). 그래프 하나를 Validate(1단계 — 어느
// 스레드나) → CreateObjects(2a) → ApplyFields(2b) → CheckRequired(2c) 순서로 한 번씩 진행하고,
// Commit은 호출자가 ConstructionContext::Commit(roots, out)으로 한다. 여러 Stage(그래프)를 한
// 트랜잭션에 올려 함께 공개할 수 있고(하드 순환 SCC — 모든 Stage의 CreateObjects 뒤에 모든 Stage의
// ApplyFields), 같은 트랜잭션에 올린 다른 그래프의 객체는 ConstructionContext::FindObject로 찾아
// 외부 참조 대상(ApplyFields의 imports)으로 준다. 고아 노드를 허용한다(도달 검사는 편의 복원만 —
// 호출자가 root·Outer로 붙잡는다).
//
// 상태 기계: 단계마다 먼저 호출 검사(생성자가 기억한 오류, 진행 중인 같은 Stage에 다시 들어오면
// Busy, 순서 위반 InvalidArgument, 소유 스레드·Registry·접근 문맥, 트랜잭션 일치·상태)를 하고, 그
// 실패는 아무 상태도 바꾸지 않는다(잘못된 호출 하나가 유효한 Stage를 망치지 않는다 — 올바른 호출로
// 계속할 수 있다). 호출 검사를 통과하면 Stage는 진행 중이 되고(그동안 생성자·hook·allocator 콜백이
// 같은 Stage의 단계를 부르면 Busy), 성공하면 다음 단계로, 실패하면 실패 상태가 되어 이후 모든
// 단계가 InvalidArgument다(다시 시도하지 않는다 — 새 Stage를 만든다). 트랜잭션에 객체를 넣은 뒤의
// 실패(CreateObjects 도중의 Create 실패, ApplyFields의 imports 확인·쓰기 실패, CheckRequired의
// 실패)는 그 트랜잭션을 그 오류로 고정한다(ConstructionContext::Fail — 이후 Commit이 실패하고
// Rollback·소멸자가 되돌린다, 부분 공개 없음). 그래서 한 트랜잭션에 올린 Stage 하나의 실패가
// 트랜잭션 전체를 실패시킨다.
// CreateObjects의 사전 확인 실패는 객체를 만들지 않았으므로 트랜잭션을 고정하지 않는다. registry와
// types가 같은 등록 저장소가 아니거나 생성자를 소유 스레드·문맥 밖에서 부르면 모든 단계가 그
// 오류(WrongContext·WrongThread)다.
//
// 스레드: 생성자·CreateObjects·ApplyFields·CheckRequired는 Registry 소유 스레드 전용이다
// (WrongThread). Validate는 ObjectRegistry에 닿지 않으므로 어느 스레드에서나 부를 수 있다(Registry
// 정책은 생성자가 사본으로 두고, TypeRegistry 조회·lease 계수는 잠금으로 보호된다). Validate를 부른
// 스레드에서 hooks(진단·Soft 수집·관찰)·마이그레이션 콜백(migrate·migrateStruct·등록 struct
// 마이그레이션)·등록 codec의 1단계 해석(객체·Registry에 닿지 않는 검증)이 실행되고 allocator가
// 쓰인다. 그래서 worker에서 부르는 호출자는 그 스레드에서 안전한 hook·마이그레이션·allocator를
// 준다(소유 스레드나 다른 worker와 동시에 쓰일 수 있으면 스레드 안전해야 한다). RequiredMissing
// 진단은 CheckRequired에서 소유 스레드로 온다. 한 Stage의 단계를 동시에 부르지 않으며, 단계 사이의
// 스레드 넘김(worker 완료 → 소유 스레드)은 호출자가 동기화한다(작업 완료 대기 등).
//
// 등록 변경: ClassRef 값(리플렉션 B9d2)은 Validate가 TypeRegistry 조회로 판정하고(미등록은
// policy.unknownClass) 값마다 그 판정을 노드 상태에 기록하며, ApplyFields는 다시 조회하지 않고 그
// 기록대로 쓴다. 그래서 Validate와 ApplyFields 사이에 소유 스레드가 클래스를 등록·해제해도 적용
// 결과는 Validate의 판정·진단과 같다(그 뒤의 등록 변경은 로드 뒤의 해제와 같다 —
// ClassRef::Resolve가 다시 확인한다).
//
// 수명: Stage는 입력 byte·노드 이름을 빌리고 노드 타입·기대 타입 lease를 쥔다(소멸 때 반환).
// allocator·registry·types는 Stage보다 오래 살아야 한다. options가 가리키는 hooks·migrationUser
// (와 그 사용자 데이터)는 Stage의 마지막 단계(Commit 뒤 BindEvents — 없으면 CheckRequired)까지
// 살아야 한다 — worker 지역 hooks를
// Validate 뒤에 버리면 안 된다(RequiredMissing이 CheckRequired에서 온다). allocator는 스레드 사이의
// 할당·해제를 지원해야 한다(Validate가 worker에서 할당한 노드 상태를 소유 스레드가 2a–2c에서 쓰고
// Stage 소멸 때 해제한다 — worker 전용 arena는 안 된다). 트랜잭션이 열려 있는 동안 GC가 진행하지
// 않으므로 Nodes()의 handle은 그 트랜잭션의 Commit·Rollback까지 공개 전 객체로 유효하다.
//
// 사용 예(A1 로더 — 5.5절 흐름):
//   ObjectGraphStage stage(allocator, registry, types, access, options); // 소유 스레드
//   ObjectGraphInput input;
//   input.bytes = objectsSection;
//   input.nodes = exportNodes;                        // Exports 표에서 만든 노드 설명
//   input.hasBase = true;
//   input.base = OuterSummary::ForNewOutermost(true); // 곧 만들 Package
//   input.importTypes = importTypes;                  // ObjectImports의 typeId
//   if (auto valid = stage.Validate(input); !valid) { // worker에서 불러도 된다
//       return valid;                                 // A1이 CorruptPackage 등으로 바꾼다
//   }
//
//   ConstructionContext transaction(registry, access); // Game 스레드(한 Pump 안)
//   auto package = transaction.Create<Package>(PackageType);
//   if (!package) {
//       return Result<void>::Failure(package.Error());
//   }
//
//   if (auto created = stage.CreateObjects(transaction, package.Value()); !created) {
//       return created;
//   }
//
//   // import 해석: 생존 패키지는 registry.FindObject, 같은 트랜잭션의 SCC 형제는
//   // transaction.FindObject로 객체 경로를 handle로 바꾼다
//   if (auto applied = stage.ApplyFields(transaction, importHandles); !applied) {
//       return applied;
//   }
//
//   if (auto checked = stage.CheckRequired(transaction); !checked) {
//       return checked;
//   }
//
//   // prepare: 대표 에셋의 AssetId(Transient) 등을 Commit 전에 쓴다
//   const ObjectHandle roots[] = {package.Value()};
//   RootRef<Object> held[1];
//   if (auto committed = transaction.Commit(roots, held); !committed) {
//       return committed;
//   }
//
//   (void)stage.BindEvents();   // 이벤트 바인딩을 게시된 객체에 다시 만든다(ED21)
//   return Result<void>::Success();
class ROCKS_OBJECTSERIALIZATION_API ObjectGraphStage {
public:
    // Registry 정책을 사본으로 두고 options를 보관한다(baseOuter·prepare·prepareUser는 쓰지
    // 않는다). 실패를 돌려줄 수 없으므로 registry와 types가 같은 등록 저장소가 아니면
    // WrongContext를, 그 밖에 소유 스레드·접근 문맥이 아니면 그 접근
    // 오류(WrongThread·WrongContext)를 기억해 이후 모든 단계가 먼저 돌려준다.
    ObjectGraphStage(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                     const ObjectAccessContext& access,
                     ObjectGraphLoadOptions options = {}) noexcept;
    ~ObjectGraphStage();
    ObjectGraphStage(const ObjectGraphStage&) = delete;
    ObjectGraphStage& operator=(const ObjectGraphStage&) = delete;

    // 1단계: envelope·노드 표·Record·값·참조를 검증하고 이후 단계의 작업량을 미리 청구한다(2단계는
    // 예산으로 실패하지 않는다). 생성자를 실행하지 않고 ObjectRegistry에 닿지 않는다(어느 스레드나
    // — 클래스 주석의 스레드 계약). 노드마다 노드 표의 정체성 규칙(Registry 정책 사본으로
    // detail::CheckNewObjectIdentity — Outer 요약은 앞 노드들로 계산하고 outer 0이면 hasBase ?
    // input.base : Outer 없음, 어느 쪽이든 앞서 나온 같은 Outer의 형제(대표 자식·이름 있는 Inner)를
    // 더한다)과 그래프 안 형제 유일성을 생성 전에 판정한다.
    //
    // 외부 참조 값(0x80000000 | i)은 1 ≤ i ≤ externalCount여야 하고, 위치마다 (import i, 기대 형식)
    // 쌍을 기록해(서로 다른 쌍마다 하나) ApplyFields가 실제 대상으로 판정하며, import마다 쓰임
    // (ExternalUses)을 모은다.
    //
    // 순서와 오류: 호출 검사(생성자가 기억한 오류 → 진행 중 Busy → 순서 InvalidArgument — 상태
    // 불변) → 옵션(hook 없는 ReportAndDefault·LoadNewerSkippingUnknown, maxObjects·
    // maxExternalReferences 2^31 − 1 초과 InvalidArgument) → envelope(magic InvalidArgument,
    // 받지 않는 formatVersion(3·4가 아님)이면 Unsupported, 정의되지 않은
    // flags·NodeTable 없는 BaseOuter· nodeCount 0·길이 부족 InvalidArgument,
    // nodeCount·externalCount 상한 CapacityExceeded, NodeTable 노드 타입 0·남는 byte
    // InvalidArgument) → 노드 출처(NodeTable과 input.nodes가 둘 다 있거나 둘 다 없음, NodeTable의
    // BaseOuter 비트와 hasBase 불일치, input.nodes 수가 nodeCount와 다름·타입 0, importTypes 수가
    // externalCount와 다름·타입 0, hasBase인데 base.pathBytes가 MaxObjectPathBytes 초과 —
    // InvalidArgument) → 노드 k마다(타입 미등록 NotFound → Abstract·생성 함수 없음 Unsupported →
    // 배치 Unsupported → outer가 자기 번호 이상 InvalidArgument → 정체성 규칙(WorldOnly
    // Unsupported, 이름 형식·패키지 규칙·패키지 이름·빈 이름·대표 자식 InvalidArgument, 객체 경로 4
    // KiB 초과 CapacityExceeded) → 형제 중복 InvalidArgument(파일 손상) → Record(schema가 노드
    // 타입과 다름 InvalidArgument, 버전 Unsupported, 마이그레이션, 모르는 필드 정책, Transient 존재
    // Unsupported, excludedFlags 존재 InvalidArgument, 값 — 참조 값의 범위: nodeCount 초과·외부
    // 번호 0·externalCount 초과 InvalidArgument)) → 참조(importTypes 미등록 NotFound·클래스 아님
    // TypeMismatch → token마다 노드 대상의 기대 형식 TypeMismatch·외부 참조의 선언 타입과 기대
    // 타입이 양립하지 않음 TypeMismatch, 기대 타입 미등록 NotFound) → 예산(CapacityExceeded). 할당
    // 실패는 OutOfMemory다.
    Result<void> Validate(const ObjectGraphInput& input) noexcept;

    // Validate가 모은 외부 참조 i의 쓰임이다(i − 1 위치, 크기 = externalCount — 저장의
    // GraphExternal과 같은 집계 규칙이라 A1이 Dependencies와 대조한다). 1단계가 해석한 파일 값
    // 기준이다: LoadNewerSkippingUnknown으로 건너뛴 필드·멤버의 외부 참조는 세지 않고,
    // 마이그레이션이 바꾼 참조는 결과 값으로 센다(그래서 새 버전 파일은 저장 때의 집계보다 작을 수
    // 있다 — A1이 Dependencies와 대조할 때 유의한다). Validate가 성공하기 전에는 비어 있고, 성공한
    // 뒤에는 이후 단계의 실패와 무관하게 Stage가 살아 있는 동안 유효하다.
    Span<const GraphExternalUse> ExternalUses() const noexcept;

    // 2a: 노드 객체를 local ID 순서로 transaction에 만든다(노드 표의 Outer·이름 — outer 0은
    // baseOuter, hasBase가 아니면 Outer 없음). 만들기 전에 Registry 상태를 확인하므로 이후 Create가
    // 실패할 수 있는 이유는 할당·슬롯 상한·종료·재진입뿐이다. baseOuter는 생존 객체이거나 이
    // 트랜잭션의 객체(예: 같은 트랜잭션에서 방금 만든 Package)다.
    //
    // 순서와 오류: 호출 검사(상태 불변 — 생성자가 기억한 오류 → 진행 중 Busy → Validate 뒤가
    // 아니면 InvalidArgument → 접근 WrongThread·WrongContext → transaction이 이 Registry·접근
    // 문맥의 것이 아니면 WrongContext → 트랜잭션 상태 규칙(ConstructionContext::CheckOpen —
    // 끝났으면 InvalidArgument, 고정된 오류면 그 오류 — 이름 점유 확인보다 먼저)) → 사전
    // 확인(실패하면 실패 상태, 트랜잭션은 고정하지 않는다): hasBase와 baseOuter 유무 불일치
    // InvalidArgument → Registry 정책에 WorldOnly 생성 키가 있고 transaction의 키가 다르면
    // WorldOnly 노드가 하나라도 있을 때 Unsupported(1단계는 키를 판정하지 않는다) → (hasBase)
    // transaction.DescribeOuter(baseOuter)의 오류(StaleHandle 등)와 그
    // isOutermost·outermostIsPackage·pathBytes가 input.base와 다름 InvalidArgument(handle·Inner
    // 유무는 비교하지 않는다) → 기준 Outer 노드마다 실제 요약으로 정체성 규칙 재판정(기준 Outer에
    // 이름 있는 Inner가 있는데 대표 노드, 대표 자식이 있는데 이름 있는 노드 — InvalidArgument) →
    // 기준 Outer 노드 이름의 점유(대표 노드는 빈 비교 키 — 기준 Outer에 이미 대표 자식이 있으면
    // AlreadyExists), hasBase가 아니면 outer 0 이름 있는 노드의 최상위 이름 공간 점유
    // (AlreadyExists) → Name intern(1단계가 기록한 Name 표시 문자열을 registry의
    // RegistryOptions::names pool로 — None 문자열은 기본 None, None이 아닌 값이 있는데 pool이
    // 없으면 Unsupported, pool 한도 CapacityExceeded·OutOfMemory·ShuttingDown. 손상이 아니라 pool
    // 상태이고 이미 intern한 entry는 pool에 남는다, 그래프 안 같은 표시는 한 번만 intern한다 —
    // Docs/Design/ReflectionExtensions.ko.md 4.1절. TryIntern이 부르는 pool allocator callback이
    // Registry에 재진입해 이름을 점유하면 뒤의 Create가 AlreadyExists로 실패하고 트랜잭션이
    // 고정된다 — 계약 위반) → 생성(Create의 오류 — 할당 OutOfMemory·슬롯
    // CapacityExceeded·ShuttingDown·Busy, 트랜잭션은 그 오류로 고정된다). 사전 확인·intern 실패는
    // 아무것도 만들지 않는다. 실패하면 Nodes()는 비어 있다.
    Result<void> CreateObjects(ConstructionContext& transaction,
                               ObjectHandle baseOuter = {}) noexcept;

    // 2a 뒤의 노드 handle이다(local ID − 1 위치). 공개 전 객체라 Commit 전에는 그 트랜잭션의 Get·
    // GetForWrite·참조 대상·Commit roots로만 쓴다. CreateObjects가 성공하기 전에는 비어 있고,
    // Stage가 살아 있는 동안 유효하다. 건너뛴 노드(skipUnknownNodeTypes)의 자리는 null이다.
    Span<const ObjectHandle> Nodes() const noexcept {
        return nodes_.View();
    }

    // node 위치(local ID − 1)의 Record 저장 버전이다(A1 Summary 대조). Validate가 성공한 뒤에만
    // 되고(그 전이나 범위 밖은 InvalidArgument) 이후 단계의 실패와 무관하다.
    Result<uint32> StoredVersion(usize node) const noexcept;

    // Validate가 읽은 노드 수다(성공 전에는 0). 이후 단계의 실패와 무관하다.
    usize NodeCount() const noexcept;

    // node 위치(local ID − 1)의 노드 요약이다(레벨 본문 타입 표 대조 — LevelPackage 2.5절).
    // StoredVersion과 같은 규칙이다(Validate 성공 전이나 범위 밖은 InvalidArgument).
    //
    // 사용 예:
    //   for (usize node = 0; node < stage.NodeCount(); ++node) {
    //       auto summary = stage.NodeSummary(node);   // type·outer·선언 subobject·version
    //   }
    Result<GraphNodeSummary> NodeSummary(usize node) const noexcept;

    // node 위치 노드 값 가운데 외부 참조 i의 importMask[i − 1]가 0이 아닌 참조 값의 수다(배열
    // 원소마다, weak 포함 — Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 W3: 프리팹
    // spawn이 다른 부분 그래프의 삭제 노드를 가리키는 값을 센다). 건너뛴 노드는 0이다.
    //
    // 사용 예:
    //   auto count = stage.CountImportReferences(node, removedImports.View());
    //
    // 오류: Validate 성공 전·범위 밖·importMask 길이가 외부 참조 수와 다름 InvalidArgument.
    Result<uint32> CountImportReferences(usize node, Span<const uint8> importMask) const noexcept;

    // 2b: 1단계가 보관한 필드를 staged 객체에 쓴다(노드 참조는 2a의 handle로, 외부 참조 i는
    // imports[i − 1]로 바꾼다). imports는 생존 객체 또는 이 트랜잭션의 객체(같은 트랜잭션에 올린
    // SCC 형제 — transaction.FindObject로 찾는다)이거나 null handle(미해결 import — 확인을 건너뛰고
    // 그 외부 참조를 쓰는 필드·원소는 null이 된다, 에디터의 누락 import: AS 7.1절 15)이고 배열은
    // 호출 동안 유효해야 한다. weak 값만 쓰는 import(GraphExternalUse::weakOnly)는 살아 있지 않은
    // 이 Registry의 handle(슬롯 hold의 Held 포함)도 받아 판정 없이 그대로 쓴다(Docs/Design/
    // RocksStrata/17-StructuralChanges.ko.md 17.4절). 쓰기 전에 imports를 모두 확인하므로 확인
    // 실패는 아무 필드도 쓰지 않는다. 작업량은 1단계가 청구했다.
    //
    // 순서와 오류: 호출 검사(상태 불변 — 생성자가 기억한 오류 → 진행 중 Busy → CreateObjects 뒤가
    // 아니면 InvalidArgument → 접근 WrongThread·WrongContext → transaction의 Registry·접근 문맥
    // WrongContext → CreateObjects와 다른 트랜잭션이거나 끝난 트랜잭션 InvalidArgument → 다른
    // 단계의 실패로 고정된 트랜잭션은 그 오류) → imports 확인(imports 수가 importTypes 수와 다름
    // InvalidArgument → null이 아닌 import마다 다른 Registry의 handle WrongContext, 생존·이
    // 트랜잭션 객체가 아님(weak 전용 import 제외) StaleHandle(종료·재진입은 ShuttingDown·Busy) →
    // 실제 타입이 선언 타입의 native 파생이 아님 InvalidArgument(호출자 계약) → 기록한 (import,
    // 기대 형식) 쌍마다 실제 대상이 기대를 만족하지 않음 TypeMismatch, 확인 표 할당 OutOfMemory) →
    // 쓰기(staged 쓰기·codec의 오류 — 할당 OutOfMemory 등). imports 확인과 쓰기의 실패는 객체를
    // 만든 뒤의 실패라 Stage를 실패 상태로 두고 트랜잭션을 그 오류로 고정한다(imports 수 불일치도 —
    // 인자의 내용은 호출 검사가 아니다).
    Result<void> ApplyFields(ConstructionContext& transaction,
                             Span<const ObjectHandle> imports = {}) noexcept;

    // 2c: Required 실효 값 진단이다(4절 — 적용을 마친 staged 객체의 실효 값이 null인 Required
    // 위치마다 options.hooks->Report(RequiredMissing)가 소유 스레드에서 한 번 온다. hooks가 없으면
    // 아무것도 하지 않는다). 작업량·크기 한도를 걸지 않는다. 순서와 오류: 호출 검사(ApplyFields와
    // 같다 — ApplyFields 뒤가 아니면 InvalidArgument) → 검사(hook 실패, 할당, readStaged 없는 수동
    // Required 필드 Unsupported, Required 위치 자체의 저장 불가 값 — 예: 생성자가 둔 Required
    // Soft의 규칙 위반, MaxArrayElements를 넘는 Required 배열 — 트랜잭션을 그 오류로 고정한다).
    // 검사 동안 transaction에 Required 검사 중 표시가 선다(그 트랜잭션의 쓰기·GetForWrite·Commit
    // Busy).
    Result<void> CheckRequired(ConstructionContext& transaction) noexcept;

    // Commit 뒤: 2b가 바인딩 기록에서 모은 이벤트 바인딩을 게시된 객체에 만든다(Docs/Design/
    // EventReflection.ko.md ED21 — 공개 전 객체에는 바인딩할 수 없다). Stage를 쓰는 호출자는
    // transaction.Commit()이 성공한 뒤 한 번 부른다(LoadObjectGraph는 스스로 부른다). 만들지 못한
    // 바인딩(함수 없음·서명 다름·대상이 그 사이 사라짐·할당 실패)은 버리고 options.hooks에
    // EventBindingDropped 진단을 낸다 — 로드는 이미 게시되어 되돌릴 수 없으므로 실패로 돌려주지
    // 않는다. 발행자가 그 사이 살아 있지 않으면 그 바인딩은 진단 없이 건너뛴다.
    //
    // 순서와 오류: 호출 검사(CheckRequired 뒤가 아니면·이미 불렀으면 InvalidArgument), 노드가
    // 게시되지 않았으면(Commit 전·rollback 뒤) InvalidArgument, 접근
    // 오류(WrongThread·WrongContext). 반환: 만든 바인딩 수.
    //
    // 사용 예:
    //   auto root = transaction.Commit();
    //   if (root) {
    //       (void)stage.BindEvents();
    //   }
    Result<usize> BindEvents() noexcept;

private:
    friend struct graph_detail::StageAccess;

    enum class Phase : uint8 {
        Constructed,
        Validated,
        Created,
        Applied,
        Checked,
        // 호출 검사를 통과한 단계가 일하는 중이다(같은 Stage의 다른 호출은 Busy).
        Running,
        Failed
    };

    // 모든 단계의 첫 호출 검사(생성자가 기억한 오류 → 진행 중 Busy → expected가 아니면
    // InvalidArgument)다. 상태를 바꾸지 않는다.
    Result<void> CheckCall(Phase expected) const noexcept;
    // 소유 스레드 단계의 공통 판정(접근 → transaction의 Registry·접근 문맥)이다.
    Result<void> CheckOwnerStage(const ConstructionContext& transaction) const noexcept;
    // ApplyFields·CheckRequired 공통: CheckOwnerStage → CreateObjects의 트랜잭션인지 → 트랜잭션
    // 상태 규칙(고정된 오류).
    Result<void> CheckSameTransaction(const ConstructionContext& transaction) const noexcept;

    Allocator& allocator_;
    ObjectRegistry& registry_;
    TypeRegistry& types_;
    ObjectAccessContext access_;
    ObjectGraphLoadOptions options_;
    RegistryPolicy policy_;
    ErrorCode contextError_ = ErrorCode::None;
    Phase phase_ = Phase::Constructed;
    bool hasBase_ = false;
    // BindEvents를 불렀다(두 번 부르지 않는다).
    bool eventsBound_ = false;
    OuterSummary base_;
    uint64 transaction_ = 0;
    UniquePtr<graph_detail::StageData> data_;
    Array<ObjectHandle> nodes_;
};

// NodeTable이 있는 graph v2를 한 트랜잭션으로 복원하고 노드 1을 root로 Commit한다(Docs/Design/
// ObjectFoundations.ko.md 5.5절). ObjectGraphStage 위의 편의 API다: Validate(기준 Outer 요약 =
// DescribeOuter(baseOuter), importTypes = imports의 실제 타입) → 도달 검사 → imports의 기록한 쌍
// 판정(실제 타입을 알므로 생성자 전) → ConstructionContext → CreateObjects → ApplyFields(imports) →
// CheckRequired → prepare → Commit(). 외부 참조는 노드가 아니므로 도달 검사가 따라가지 않는다.
// 1단계는 생성자를 실행하지 않고 노드 표의 이름·정책 규칙까지 생성 전에 판정하며 2단계 몫의
// 작업량을 미리 청구한다. 2단계 실패(할당·Registry 상태·이름 점유 AlreadyExists·Required 진단 hook
// 실패·readStaged 없는 수동 Required 필드의 Unsupported·Required 위치 자체의 저장 불가 값 — 예:
// 생성자가 둔 Required Soft의 규칙 위반, MaxArrayElements를 넘는 Required 배열·prepare 실패)는 부분
// 객체 공개 없이 역순 rollback한다(이름 점유는 생성 전에 확인하므로 생성자를 실행하지 않는다).
// 할당기 통계/slot generation이 rollback 전 값으로 돌아간다는 뜻은 아니다. 원본 bytes는 호출 동안
// 유효하고 불변이어야 하며 결과는 원본을 빌리지 않는다. registry와 types는 같은 등록 저장소여야
// 한다. 다중 root·여러 그래프·호출자 Commit은 ObjectGraphStage를 직접 쓴다.
//
// 도달 검사: 노드 1에서 영속 강한 참조, inner → outer(노드 표의 outer), 패키지 정책 Registry면
// outer → inner와 기준 Outer 아래 보존으로 닿지 않는 노드가 있으면 생성 전에 InvalidArgument다(공개
// 뒤 다음 GC가 조용히 지우지 않게). 패키지 정책 Registry에서 기준 Outer가 없으면 노드 1이 아닌
// outer 0 노드(다른 패키지 — root 없이 공개되어 Discard 없이 회수된다)도 InvalidArgument다(여러
// 패키지는 ObjectGraphStage와 Commit(roots)). 편의 저장이 만든 그래프는 언제나 통과한다.
//
// 값 규칙: 모르는 필드는 policy.unknownField다. nonnull 강한 참조의 대상은 value.type 등록 타입과
// 생성 thunk의 정적 대상 타입의 native 타입이거나 그 파생이어야 하며 TypeId 별명은 허용한다.
// value.type=0은 기반 Object다. nonnull의 명시 대상 타입 미등록은 NotFound다. 소프트 참조는
// 값(에셋 ID + 객체 경로)으로 복원하며 대상을 그래프에 넣거나 찾지 않는다. Record에 없는 영속
// 필드·struct 멤버(배열 원소 struct의 멤버 포함)는 오류가 아니며 생성자 값(기준)을 유지한다(누락
// = 기준). policy.excludedFlags의 필드·멤버가 있으면 InvalidArgument다(생성자 전). Required 위치는
// 거부하지 않고, 적용 뒤·Commit 전에 staged 객체의 실효 값(파일 값이든 기준 값이든)이 null이면
// RequiredMissing을 한 번 보고한다(Required 배열은 null 원소마다 [f[i]], 생성자가 non-null로 둔
// Soft 참조가 빠지면 진단하지 않는다 — hooks가 없으면 검사하지 않는다). 그 검사는 필드별
// MaxElements·SubstituteStruct·Soft 수집을 하지 않고 작업량·크기 한도도 걸지 않는다. 배열 필드는
// 필드별 maxElements를 걸지 않고 배열마다 MaxArrayElements와 그래프 한도(maxValueBytes·
// maxTotalElements·maxTotalFields·work)로만 막는다(상한을 낮춰도 기존 데이터가 열린다).
//
// 오류 순서(5.7절): 저장소 불일치 WrongContext → 옵션(hook 없는 ReportAndDefault·
// LoadNewerSkippingUnknown·maxObjects·maxExternalReferences 2^31 − 1 초과 InvalidArgument) →
// baseOuter(DescribeOuter — 접근·StaleHandle) → imports(ObjectRegistry::AcquireType — 접근,
// 생존 객체가 아님 StaleHandle(파괴 요청·cutoff 포함 — 단계형 2b와 같은 코드), 타입 표 할당
// OutOfMemory) → 소유 스레드·접근 문맥(WrongThread·
// WrongContext — Stage 생성자) → envelope(magic InvalidArgument, formatVersion이
// 3·4가 아니면 Unsupported, 정의되지 않은 flags·NodeTable 없는
// BaseOuter·nodeCount 0·길이 부족 InvalidArgument, nodeCount·externalCount 상한 CapacityExceeded,
// NodeTable 노드 타입 0·남는 byte InvalidArgument) → 노드 출처(NodeTable 없음·BaseOuter 비트와
// baseOuter 불일치·imports 수가 externalCount와 다름 InvalidArgument) →
// 노드(ObjectGraphStage::Validate의 노드 순서 — 정체성 규칙·형제 중복·참조 값 범위 포함) →
// 참조(형식 TypeMismatch, 기대 타입 미등록 NotFound) → 예산(CapacityExceeded) → 도달 검사(패키지
// 정책의 다른 패키지 포함 InvalidArgument) → imports의 기록한 쌍 판정(기대 형식 불만족 TypeMismatch
// — 생성자 전) → 트랜잭션 시작 → 2a 사전 확인(기준 Outer 요약 불일치·실제 요약 재판정
// InvalidArgument, 이름 점유 AlreadyExists) → 2a Name intern(None이 아닌 Name 값이 있는데 Registry
// pool 없음 Unsupported, pool 한도 CapacityExceeded·OutOfMemory· ShuttingDown — 생성자 전) →
// 2단계(생성·imports 확인·적용·Required 검사·prepare·Commit).
//
// 사용 예:
//   ObjectGraphLoadOptions options;
//   options.hooks = &diagnostics;
//   auto root = LoadObjectGraph(allocator, registry, types, access, bytes.View(), options);
//   if (!root) {
//       return Result<void>::Failure(root.Error());
//   }
ROCKS_OBJECTSERIALIZATION_API Result<RootRef<Object>>
LoadObjectGraph(Allocator&, ObjectRegistry&, TypeRegistry&, const ObjectAccessContext&,
                Span<const uint8>, ObjectGraphLoadOptions = {}) noexcept;

// 미뤄 둔 이벤트 연결을 받은 차례로 잇고 이은 수를 돌려준다(ObjectGraphLoadOptions::
// deferredEvents). 함수를 찾지 못한 연결은 keepUnresolved면 미해결 레코드로 남기고 아니면 버린다.
// 발행자나 대상이 여전히 살아 있지 않은 것, 이미 있는 것은 건너뛴다. 소유 스레드에서 부른다.
//
// 사용 예:
//   Array<GraphDeferredEvent> events(allocator);
//   options.deferredEvents = &events;      // 그래프마다 같은 목록을 준다
//   ...
//   (void)BindDeferredEvents(registry, access, events.View(), true);
ROCKS_OBJECTSERIALIZATION_API usize BindDeferredEvents(ObjectRegistry& registry,
                                                       const ObjectAccessContext& access,
                                                       Span<const GraphDeferredEvent> events,
                                                       bool keepUnresolved) noexcept;

// NodeTable 노드 종류다(graph 형식 3 — Docs/Design/Prefab 10.4절). 객체 노드는 새 객체를 만들고,
// 선언 subobject 노드는 소유 노드가 만든 subobject에 묶인다(항상 소유 노드가 있다 — outer ≥ 1).
inline constexpr uint8 GraphNodeKindObject = 0;
inline constexpr uint8 GraphNodeKindDeclaredSubobject = 1;

// NodeTable 항목 하나다(ReadGraphNodeTable).
struct GraphNodeTableEntry {
    // 노드 객체의 타입이다. 선언 subobject 노드(kind 1)는 0이다 — 그 타입은 소유 타입의 subobject
    // 표에서만 나오므로 registry 없이는 모른다.
    TypeId type{};
    // 0 = 그래프 밖, 1..자기 번호 − 1 = 노드(선언 subobject 노드는 소유 노드 — 언제나 1 이상).
    uint32 outer = 0;
    // 노드 종류다(GraphNodeKindObject·GraphNodeKindDeclaredSubobject).
    uint8 kind = GraphNodeKindObject;
    // 선언 subobject 노드의 SubobjectGuid다(kind 0이면 0).
    Guid subobject{};
    // 노드 Record 전체 byte다(입력 bytes 안 — 입력이 사는 동안 유효). 내용은 검사하지 않는다(프리팹
    // override 수집이 원형 본문 노드 값을 단위로 찾는다 — Docs/Design/Prefab 13.4절).
    Span<const uint8> record{};
    // 노드의 이름이다(입력 bytes 안). 선언 subobject 노드는 비어 있다. 그 이름은 소유 타입의 필드가
    // 정한다.
    StringView name{};
};

// graph v2 bytes의 머리와 NodeTable을 registry 없이 읽어 노드마다 out에 담는다(Docs/Design/Prefab/
// 08-Pf2ArchetypeData.ko.md 11.4절 — 프리팹 노드 정보 검증이 Stage 없이 쓴다). Record는 경계만
// 확인하고 내용은 읽지 않는다(항목의 record가 그 범위다). 어느 스레드에서나 부른다(입력 byte만
// 읽는다).
//
// 사용 예:
//   Array<GraphNodeTableEntry> nodes(allocator);
//   if (auto read = ReadGraphNodeTable(allocator, body, MakePrefabGraphLimits(), nodes); !read) {
//       return read;
//   }
//
// 오류(실패하면 out은 빈다): limits의 maxObjects·maxExternalReferences가 2^31 − 1 초과
// InvalidArgument, envelope 손상(magic·정의되지 않은 flags·nodeCount 0·길이 부족·항목 타입 0·모르는
// 노드 종류·소유 노드 없는(outer 0) 선언 subobject 항목·남는 byte) CorruptData, formatVersion이
// 3·4가 아님 Unsupported, nodeCount·externalCount 상한 CapacityExceeded, NodeTable 없음
// InvalidArgument, 자기 번호 이상을 가리키는 outer CorruptData, 작업량 한도 CapacityExceeded, 할당
// 실패 OutOfMemory.
ROCKS_OBJECTSERIALIZATION_API Result<void>
ReadGraphNodeTable(Allocator& allocator, Span<const uint8> bytes, const ObjectGraphLimits& limits,
                   Array<GraphNodeTableEntry>& out) noexcept;

// graph v2 bytes의 외부 참조 수(header externalCount — import slot 수)를 registry 없이 읽는다
// (Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E9 W5 — 프리팹 쿠킹 해석이 그래프마다
// import 표 길이와 대조한다). ReadGraphNodeTable과 같은 envelope 검사를 한다(NodeTable 유무는 보지
// 않는다). 어느 스레드에서나 부른다(입력 byte만 읽는다).
//
// 사용 예:
//   auto externals = ReadGraphExternalCount(allocator, body, MakePrefabGraphLimits());
//   if (!externals) {
//       return Result<void>::Failure(externals.Error());
//   }
//   if (externals.Value() != imports.Size()) { /* 손상 */ }
//
// 오류: ReadGraphNodeTable과 같은 envelope 오류(limits 상한 InvalidArgument, 손상 CorruptData,
// formatVersion Unsupported, 상한·작업량 CapacityExceeded, 할당 실패 OutOfMemory).
ROCKS_OBJECTSERIALIZATION_API Result<uint32>
ReadGraphExternalCount(Allocator& allocator, Span<const uint8> bytes,
                       const ObjectGraphLimits& limits) noexcept;

// graph bytes의 형식 버전(ObjectGraphFormatVersion 또는 PackedObjectGraphFormatVersion)을 머리
// 8byte만 보고 읽는다. 저장된 byte의 해시와 견주려고 다시 저장할 때, 묶음이 생기기 전에 저장한
// 본문이면 ObjectGraphSaveOptions::packStructArrays를 끄는 데 쓴다(Docs/Design/
// PackedStructArray.ko.md 6.2절). 뒤 내용은 검사하지 않는다. 어느 스레드에서나 부른다.
//
// 사용 예:
//   auto version = ReadGraphFormatVersion(body);
//   if (!version) {
//       return Result<void>::Failure(version.Error());
//   }
//   options.packStructArrays = version.Value() >= PackedObjectGraphFormatVersion;
//
// 오류: 8byte보다 짧거나 magic이 다름 CorruptData, 모르는 버전 Unsupported.
ROCKS_OBJECTSERIALIZATION_API Result<uint32>
ReadGraphFormatVersion(Span<const uint8> bytes) noexcept;

// NodeTable이 있는 그래프에 저장된 PropertyBag 배치를 모두 모은다. 배치마다 서술 목록 하나를 처음
// 나온 순서로 out에 담고, 같은 배치와 빈 묶음은 담지 않는다. 서술의 뜻(이름 규칙, 가리키는 형식의
// 등록)은 보지 않는다.
//
// 묶음 배치는 TypeRegistry를 만든 스레드만 등록할 수 있어, 다른 스레드의
// ObjectGraphStage::Validate는 처음 보는 배치를 만나면 WrongThread다. 그때 이 함수로 배치를 모으고,
// 만든 스레드에서 PropertyBagLayouts::Acquire로 등록한 lease를 쥔 채 다시 검증한다. registry에 닿지
// 않으므로 어느 스레드에서나 부른다.
//
// 사용 예:
//   Array<Array<PropertyBagPropertyDesc>> layouts(allocator);
//   if (auto read = CollectGraphPropertyBags(allocator, body, limits, layouts); !read) {
//       return read;
//   }
//   // 만든 스레드에서
//   for (const Array<PropertyBagPropertyDesc>& descs : layouts) {
//       auto lease = types.PropertyBags().Acquire(descs.View());
//   }
//
// 오류(실패하면 out은 빈다): ReadGraphNodeTable의 오류, Record·컨테이너·묶음 손상 CorruptData, 중첩
// 깊이가 MaxStructDepth를 넘음 CapacityExceeded, 할당 실패 OutOfMemory.
ROCKS_OBJECTSERIALIZATION_API Result<void>
CollectGraphPropertyBags(Allocator& allocator, Span<const uint8> bytes,
                         const ObjectGraphLimits& limits,
                         Array<Array<PropertyBagPropertyDesc>>& out) noexcept;

} // namespace rocks
