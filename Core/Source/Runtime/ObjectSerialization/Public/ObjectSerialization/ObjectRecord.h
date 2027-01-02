#pragma once

#include <Core/Optional.h>
#include <Object/AssetId.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>

// 게시된 객체 하나의 전부 저장 Record와 Record 단위 조회다(Docs/Design/Prefab/10-Pf4Override.ko.md
// 13.4절). 프리팹 override 수집이 인스턴스 노드의 값을 원형 본문 Record와 단위마다 byte로 비교하고,
// 추가 노드를 Record로 기록할 때 쓴다. 필드 루프는 그래프 저장과 같다(같은 thunk·같은 순서·같은
// wire) — 그래서 같은 값이면 그래프 본문 노드 Record의 그 필드와 같은 byte다(참조 번호를 같게
// 매기면).
namespace rocks {

struct TextWireValue;

// 참조 값 하나를 번호(U32 wire)로 바꾸는 콜백이다. target은 살아 있고 기대 형식 검사를 지난
// 대상이다(null은 콜백 없이 0, 죽은 weak 대상도 콜백 없이 0). weak이면 약한 참조 출현이다. 돌려준
// 번호를 그대로 쓴다(0 = null). 실패를 돌려주면 encode가 그 오류로 끝난다.
struct ObjectRecordReferences {
    Result<uint32> (*number)(ObjectHandle target, bool weak, void* user) noexcept = nullptr;
    void* user = nullptr;
};

// EncodeObjectRecord 옵션이다.
struct ObjectRecordOptions {
    // 값 한도·작업량이다(그래프와 같은 뜻 — maxBytes는 Record 전체 byte).
    ObjectGraphLimits limits;
    // excludedFlags의 필드는 쓰지 않는다(Cooked 비교면 EditorOnly). rejectMissingRequired는
    // 보지 않는다(수집은 Required 검사가 아니다 — 거짓으로 둔다).
    FieldEncodePolicy policy;
    // 진단·Soft 참조 바꾸기를 받는다. 비교 대상 본문이 저장 hook으로 Soft 값을 바꿔
    // 썼으면(WorldBody 공통 Soft 바꾸기 — 리디렉트·이름 변경) 같은 hook을 넘겨야 가짜 차이가 생기지
    // 않는다.
    FieldCodecHooks* hooks = nullptr;
    // 쓰지 않을 최상위 필드 ID다(소유 목록·spawn이 정하는 값 — Docs/Design/Prefab 13.2절 P4-D9·
    // P4-D10). 스키마에 없는 ID는 무시한다.
    Span<const Guid> skipFields{};
    // 참이면 이벤트 필드의 바인딩 기록을 쓴다(그래프 저장과 같은 RecordList — 대상 참조는 같은
    // 콜백). 거짓이면 이벤트 필드를 쓰지 않는다.
    bool events = false;
};

// object의 모든 비Transient 필드(옵션이 건너뛰는 필드 말고)를 스키마 순서로 쓴 Record 하나(schema =
// 객체 타입, 버전 = 지금 스키마 버전)를 돌려준다. 기준 없이 모든 값을 쓴다(차이 쓰기 없음). 참조는
// references.number가 정한 번호로 쓴다. Registry 소유 스레드에서 부른다(encode 동안 객체를
// 고정한다 — 그래프 저장과 같은 PinForEncode).
//
// 사용 예(참조를 원형 노드 번호로 — 표 밖 대상은 거부):
//   ObjectRecordReferences references;
//   references.number = [](ObjectHandle target, bool, void* user) noexcept -> Result<uint32> {
//       const uint32* found = static_cast<NodeNumbers*>(user)->Find(target);
//       return found ? Result<uint32>::Success(*found)
//                    : Result<uint32>::Failure(ErrorCode::InvalidArgument);
//   };
//   references.user = &numbers;
//   auto record = EncodeObjectRecord(allocator, registry, access, node, references, {});
//
// 오류: number 콜백 null InvalidArgument, 죽은 object·다른 Registry의 handle·접근 오류(그대로),
// 강한 참조 대상이 죽음 StaleHandle·Destroyed, 다른 Registry의 대상 WrongContext, 기대 형식 다름
// TypeMismatch, 콜백 오류(그대로), 필드 encode·한도 오류(CapacityExceeded 등), 할당 실패.
ROCKS_OBJECTSERIALIZATION_API Result<Array<uint8>>
EncodeObjectRecord(Allocator& allocator, ObjectRegistry& registry,
                   const ObjectAccessContext& access, ObjectHandle object,
                   const ObjectRecordReferences& references,
                   const ObjectRecordOptions& options = {}) noexcept;

// Record 안 단위 값 하나다(FindRecordUnit).
struct RecordUnit {
    uint32 wireType = 0;
    // 값 payload다(입력 Record 안 — 입력이 사는 동안 유효).
    Span<const uint8> payload{};
};

// Record 하나를 한 번 열어 단위를 여러 번 찾는 색인이다(Docs/Design/Prefab 13.7.1절 — 수집이
// 노드마다 단위 수만큼 Record를 다시 열지 않게). 단계마다 마지막으로 연 reader를 기억해 같은
// payload면 다시 쓴다(형제 멤버 단위가 같은 struct Record를 다시 열지 않는다). 찾기 규칙·오류는
// FindRecordUnit과 같다. record와 scratch는 색인보다 오래 산다. 한 스레드에서 쓴다.
//
// 사용 예:
//   RecordUnitIndex index(allocator);
//   if (auto opened = index.Open(nodeRecord); !opened) {...}
//   for (각 단위 path) { RecordUnit unit; bool found = false; index.Find(path, unit, found); }
class ROCKS_OBJECTSERIALIZATION_API RecordUnitIndex {
public:
    explicit RecordUnitIndex(Allocator& scratch) noexcept : scratch_(scratch) {
    }

    RecordUnitIndex(const RecordUnitIndex&) = delete;
    RecordUnitIndex& operator=(const RecordUnitIndex&) = delete;

    // record를 연다(앞 색인은 버린다). 빈 record는 "모든 단위 없음"이다(기준 Record가 없는 노드).
    // 오류: Record 손상(머리·TLV 경계) CorruptData, 할당 실패(색인은 빈다).
    Result<void> Open(Span<const uint8> record) noexcept;

    // path의 끝 필드 wire·payload를 찾는다(없는 단계면 found 거짓). 오류: Open 전 InvalidArgument,
    // 빈 path·MaxPropertyPathSteps 초과 InvalidArgument, 중간 단계 wire가 Record가 아님
    // TypeMismatch, 중첩 Record 손상 CorruptData, 할당 실패.
    Result<void> Find(Span<const Guid> path, RecordUnit& unit, bool& found) noexcept;

    // 지금까지 연 reader 수다(Open 포함 — 재사용 확인·진단용).
    usize OpenedReaders() const noexcept {
        return opened_;
    }

private:
    Allocator& scratch_;
    Span<const uint8> record_{};
    bool ready_ = false;
    // 단계마다 마지막으로 연 Record 범위와 그 reader다.
    Span<const uint8> spans_[MaxPropertyPathSteps]{};
    Optional<RecordReader> readers_[MaxPropertyPathSteps];
    usize opened_ = 0;
};

// record에서 path(필드 ID 사슬 — 최상위 필드, 그 뒤는 중첩 struct Record의 멤버)를 따라 내려가 끝
// 필드의 wire와 payload를 찾는다. 중간 단계는 wire Record여야 한다. 사슬 중 어느 단계라도 없으면
// found 거짓이다(차이 저장 본문에서는 "기준과 같음"이다). scratch는 Record 색인에 쓴다.
//
// 사용 예:
//   RecordUnit unit;
//   bool found = false;
//   if (auto read = FindRecordUnit(allocator, nodeRecord, unitPath, unit, found); !read) {...}
//   if (!found) { /* 기준 Record에서 찾는다 */ }
//
// 오류: 빈 path·MaxPropertyPathSteps 초과 InvalidArgument, Record 손상(머리·TLV 경계) CorruptData,
// 중간 단계 wire가 Record가 아님 TypeMismatch, 할당 실패.
ROCKS_OBJECTSERIALIZATION_API Result<void> FindRecordUnit(Allocator& scratch,
                                                          Span<const uint8> record,
                                                          Span<const Guid> path, RecordUnit& unit,
                                                          bool& found) noexcept;

// Set 원소·Map 항목 하나다(ReadKeyedEntries). key는 그 key의 wire payload(PathKey 정규형과 같은
// byte), value는 Map 값의 payload(Set은 비어 있다)다. 둘 다 입력 payload 안이다.
struct KeyedEntry {
    Span<const uint8> key{};
    Span<const uint8> value{};
};

// Set·Map payload의 원소·항목 wire와 항목들이다(ReadKeyedEntries).
struct KeyedEntries {
    explicit KeyedEntries(Allocator& allocator) noexcept : entries(allocator) {
    }

    uint32 keyWire = 0;
    // Map 값 wire다(Set은 0).
    uint32 valueWire = 0;
    Array<KeyedEntry> entries;
};

// wireType(Set·Map)의 payload를 원소·항목으로 자른다(삽입 순서 그대로). key 자리 wire는
// Bool·U32·U64·I64·Guid·String·Bytes·SoftObjectReference, Map 값은 단일 값 wire(그 key wire와
// F32·F64·Text)만 받는다. wire만 보므로 참조 원소도 받는다(Set 원소·Map 키·값의 ObjectRef·
// WeakObjectRef는 U32다) — key 단위로 다룰지는 호출자가 FieldSchema(키·값 ValueKind, Registry
// 컨테이너 여부)로 정한다(Docs/Design/Prefab 13.2절 P4-D8). out은 들어올 때 비운다.
//
// 사용 예:
//   KeyedEntries entries(allocator);
//   if (auto read = ReadKeyedEntries(unit.wireType, unit.payload, entries); !read) { ... }
//
// 오류: wireType이 Set·Map이 아님 InvalidArgument, 받지 않는 key·값 wire(Record·InstancedStruct
// 값 포함) Unsupported, payload 잘림·남는 byte·Bool 값이 0·1이 아님 CorruptData, 할당 실패(out은
// 빈다).
ROCKS_OBJECTSERIALIZATION_API Result<void>
ReadKeyedEntries(uint32 wireType, Span<const uint8> payload, KeyedEntries& out) noexcept;

// 이벤트 필드 바인딩 기록 항목 하나다(ReadRecordEventBindings). target은 참조
// 번호(EncodeObjectRecord 콜백·그래프 노드 번호 — 0 = null), function은 FunctionId다.
struct RecordEventBinding {
    uint32 target = 0;
    Guid function;
};

// 이벤트 필드 단위(wire RecordList — 그래프 저장·EncodeObjectRecord(events 참)가 쓰는 바인딩
// 기록)를 항목으로 자른다(저장 순서 그대로). 프리팹 override 수집이 인스턴스와 원형의 바인딩을
// 항목으로 비교할 때 쓴다(Docs/Design/Prefab 13.7.1절 — spawn이 버리는 바인딩을 차이로 보지 않게).
// 참조 wire는 U32(번호)만 받는다. out은 들어올 때 비운다.
//
// 사용 예:
//   Array<RecordEventBinding> bindings(allocator);
//   if (auto read = ReadRecordEventBindings(allocator, unit.wireType, unit.payload, bindings);
//       !read) { ... }
//
// 오류: wireType이 RecordList가 아님 InvalidArgument, 항목 schema·판·멤버가 바인딩 기록 형식이 아님
// (모르는·중복·빠진 멤버, 0 FunctionId, 남는 byte) CorruptData, 할당 실패(out은 빈다).
ROCKS_OBJECTSERIALIZATION_API Result<void>
ReadRecordEventBindings(Allocator& scratch, uint32 wireType, Span<const uint8> payload,
                        Array<RecordEventBinding>& out) noexcept;

// record(쓰기 가능한 Record byte) 안의 모든 struct Record 중 schema가 structType인 것에서 field
// 멤버(wire Guid)의 값을 map(옛 값) 결과로 제자리에서 바꾼다. 내려가는 곳: 필드·멤버 Record, Record
// 목록 항목, Optional 안 Record, Map 값 Record, InstancedStruct(필드 값·배열 원소·Map 값). 길이가
// 바뀌지 않는 덮어쓰기라 Record 배치는 그대로다. 프리팹 override 수집이 인스턴스 Record 안의
// SoftEntityId 값(World 타입 — Core가 모르는 struct)을 파생 ID → NodeGuid로 되돌릴 때 쓴다(Docs/
// Design/Prefab 13.7절). map이 옛 값을 그대로 돌려주면 바꾸지 않는다. 바꾼 수를 돌려준다.
//
// 사용 예:
//   auto changed = RewriteRecordGuids(allocator, record.View(), softEntityType, entityField,
//                                     normalize, &table);
//
// 오류: map null·structType 0·field 0 InvalidArgument, Record 손상 CorruptData, 중첩 깊이가
// MaxStructDepth를 넘음 CapacityExceeded, map의 오류(그때까지 바꾼 값은 남는다), 할당 실패.
ROCKS_OBJECTSERIALIZATION_API Result<usize>
RewriteRecordGuids(Allocator& scratch, Span<uint8> record, TypeId structType, Guid field,
                   Result<Guid> (*map)(Guid value, void* user) noexcept, void* user) noexcept;

// RewriteRecordGuids의 값 단위 입구다: wireType 값 하나의 payload(쓰기 가능한 byte — Record 필드
// 단위 값·Map 값 조각 등) 안에서 같은 위치(Record·InstancedStruct·Record 목록 항목·Optional 안
// Record·Map 값 Record·ValueArray의 InstancedStruct 원소)를 내려가 바꾼다. Record가 없는 wire(Guid
// 등 단일 값)는 0을 돌려준다 — 단위 끝이 struct 멤버 Guid 자체인 값은 호출자가 그 Guid를 직접
// 본다. 프리팹 배치 override payload의 SoftEntityId를 레벨 복제가 다시 매길 때 쓴다(Docs/Design/
// Prefab/11-Pf5Placement.ko.md 14.9절).
//
// 사용 예:
//   auto changed = RewriteWireValueGuids(allocator, value.wireType,
//                                        Span<uint8>(value.payload.Data(), value.payload.Size()),
//                                        softEntityType, entityField, remap, &table);
//
// 오류: RewriteRecordGuids와 같다.
ROCKS_OBJECTSERIALIZATION_API Result<usize>
RewriteWireValueGuids(Allocator& scratch, uint32 wireType, Span<uint8> payload, TypeId structType,
                      Guid field, Result<Guid> (*map)(Guid value, void* user) noexcept,
                      void* user) noexcept;

// 참조 번호(U32 wire — 0이 아님) 하나의 새 번호를 정하는 콜백이다. 같은 값을 돌려주면 바꾸지
// 않는다(0을 돌려주면 null이 된다). 실패를 돌려주면 다시 쓰기가 그 오류로 끝난다(버퍼는 그대로 —
// 다시 쓰기는 모든 자리를 걷은 뒤에 한 번에 쓴다).
using ReferenceNumberMap = Result<uint32> (*)(uint32 wire, void* user) noexcept;

// RewriteRecordReferences·RewriteUnitReferences의 결과다.
struct ReferenceRewriteResult {
    // 바꾼 참조 수다.
    usize changed = 0;
    // 스키마로 풀 수 없어 건드리지 않은 자리 수다: 지금 스키마에 없는 멤버(옛 스키마 Record), 등록
    // 해제된 InstancedStruct 타입·struct, 수동 codec(Opaque) 참조 필드. 그 안에 참조 번호가 있었을
    // 수 있다 — 번호 표가 항등이 아니면 호출자가 그 값을 믿지 않는다(Docs/Design/Prefab 16.6절).
    usize unknownMembers = 0;
    // 헤더 schemaVersion이 지금 스키마 버전과 다른 객체·struct Record 수다(지금 스키마로 걸었다 —
    // 알림용, 위험 판정은 changedInMismatched). 단위 입구는 payload에 버전이 없어 바깥 Record를
    // 세지 않는다(호출자가 typeVersions로 판단한다).
    usize versionMismatches = 0;
    // changed 가운데 버전이 다른 Record 안에서 바꾼 수다. 위험은 이 자리뿐이다(지금 참조인 자리가
    // 그 버전에서는 U32 정수였을 수 있다 — 바꾸지 않은 자리·정수 자리는 다시 매기기와 상관없다).
    // 수집은 이 수가 0이 아니면 그 옮긴 항목을 버린다(단위 입구는 typeVersions가 다르고 changed가
    // 0이 아닐 때, Docs/Design/Prefab 16.6절).
    usize changedInMismatched = 0;
};

// 단위 입구가 받는 값 자리다.
enum class ReferenceUnitSlot : uint8 {
    // 끝 필드의 값 전체다(PrefabValueOverride payload).
    Whole = 0,
    // 끝 필드(Map)의 값 하나다(PrefabKeyOverride value — 필드 값 배치: Record는 길이 없이 내용).
    MapValue = 1
};

// record(쓰기 가능한 객체·struct Record byte — 헤더 schema의 등록 타입)의 모든 참조 번호를 스키마를
// 따라 찾아 map 결과로 제자리에서 바꾼다. 참조 wire는 U32라 wire만으로는 uint32 값과 가를 수 없어
// 스키마로 걷는다: 강한·weak 참조 필드·멤버, 배열·정적 배열 원소(ValueArray U32·struct
// RecordList), Optional 안 struct, Map 값(참조·struct·InstancedStruct — 키는 참조가 될 수 없다),
// struct Record 멤버, InstancedStruct(wire 헤더의 타입), PropertyBag(서술에서 다시 계산한 배치
// struct — 배치 표 Acquire라 생성 스레드면 등록한다, Docs/Design/ReflectionExtensions.ko.md
// 28.3절), 이벤트 필드 바인딩 기록의 대상 번호.
// 길이가 바뀌지 않는 덮어쓰기라 Record 배치는 그대로다. 모든 자리를 걷은 뒤 한 번에 쓰므로 실패하면
// 버퍼는 바뀌지 않는다. 프리팹 수집이 옮긴 override 항목의 노드 주소 번호를 다시 매길 때
// 쓴다(Docs/Design/Prefab 16.6절). 바꾼 수, 풀 수 없는 자리 수, 버전이 다른 Record 수를 돌려준다.
//
// 사용 예:
//   auto rewritten = RewriteRecordReferences(allocator, types,
//                                            Span<uint8>(added.record.Data(), added.record.Size()),
//                                            &Renumber, &table);
//   if (rewritten && rewritten.Value().unknownMembers != 0) { /* 표가 항등이 아니면 버린다 */ }
//
// 오류: map null InvalidArgument, 헤더 타입이 등록되지 않음 NotFound(lease 오류 그대로), 단계
// wire(Map은 키·값 모두)가 스키마와 다름 TypeMismatch, Record 손상 CorruptData(InstancedStruct
// 내용 헤더가 struct가 아닌 타입이면 손상이다), 중첩 깊이가 MaxStructDepth를 넘음
// CapacityExceeded, map의 오류, 할당 실패 — 어느 오류든 버퍼는 그대로다.
ROCKS_OBJECTSERIALIZATION_API Result<ReferenceRewriteResult>
RewriteRecordReferences(Allocator& scratch, TypeRegistry& types, Span<uint8> record,
                        ReferenceNumberMap map, void* user) noexcept;

// lease 타입의 단위 path(필드 ID 사슬 — 최상위 필드, 그 뒤는 struct 멤버 — MakeUnitRecord와 같은
// 경로)의 값(wireType·payload, 쓰기 가능)에서 참조 번호를 RewriteRecordReferences와 같은 규칙으로
// 바꾼다. slot이 MapValue면 끝 필드는 Map이고 payload는 그 값 하나다. types는 InstancedStruct 타입
// 조회용이다.
//
// 사용 예:
//   auto rewritten = RewriteUnitReferences(allocator, types, lease, value.path.View(),
//                                          ReferenceUnitSlot::Whole, value.wireType,
//                                          Span<uint8>(value.payload.Data(),
//                                                      value.payload.Size()),
//                                          &Renumber, &table);
//
// 오류: map null·빈 path·MaxPropertyPathSteps 초과·중간 단계가 struct가 아님·MapValue인데 끝이
// Map이 아님 InvalidArgument, 없는 단계 NotFound, 끝 필드·Map 값의 스키마 wire와 다른 wireType
// TypeMismatch, 그 밖은 RewriteRecordReferences와 같다.
ROCKS_OBJECTSERIALIZATION_API Result<ReferenceRewriteResult>
RewriteUnitReferences(Allocator& scratch, TypeRegistry& types, const TypeLease& lease,
                      Span<const Guid> path, ReferenceUnitSlot slot, uint32 wireType,
                      Span<uint8> payload, ReferenceNumberMap map, void* user) noexcept;

// VisitRecordReferenceSlots·VisitUnitReferenceSlots가 넘기는 참조 자리 하나다(콜백 동안만 산다).
struct ReferenceSlotInfo {
    // 0이 아닌 참조 번호다.
    uint32 number = 0;
    // 자리까지의 필드 경로다: Record 입구는 그 Record의 필드부터, 단위 입구는 단위 경로(최상위
    // 필드와 struct 멤버)부터다. 배열 원소는 그 배열 필드 단계의 Index selector다. 깊이가
    // MaxPropertyPathSteps를 넘으면 앞 MaxPropertyPathSteps 단계만 담고 addressable이 거짓이다.
    Span<const PathStep> path{};
    // weak 참조 자리인지다(이벤트 바인딩 대상은 거짓).
    bool weak = false;
    // path(필드·Index 단계)로 자리를 다시 찾을 수 있는지다. Map 값·Optional 안·InstancedStruct
    // 안·이벤트 바인딩 대상·MapValue 단위 안의 자리는 거짓이다.
    bool addressable = false;
};

// 참조 자리 하나를 받는 콜백이다. 실패를 돌려주면 걷기가 그 오류로 끝난다.
using ReferenceSlotVisit = Result<void> (*)(const ReferenceSlotInfo& slot, void* user) noexcept;

// record(객체·struct Record byte — 헤더 schema의 등록 타입)의 참조 자리를 RewriteRecordReferences와
// 같은 스키마 걷기로 찾아 자리마다 visit을 부른다(byte는 바꾸지 않는다). 프리팹 Apply 준비가 추가
// 노드 record의 참조가 어느 층을 가리키는지, 행(본문 → 중첩 참조)으로 담을 수 있는 자리인지 볼 때
// 쓴다(Docs/Design/Prefab/18-Pf7c1Plan.ko.md 16.29.10절). 결과의 changed는 늘 0이고,
// unknownMembers가 0이 아니면 걷지 못한 자리에 참조가 있었을 수 있다.
//
// 사용 예:
//   auto visited = VisitRecordReferenceSlots(allocator, types, added.record.View(), &OnSlot,
//   &state); if (visited && visited.Value().unknownMembers != 0) { /* 모르는 참조가 있을 수 있다 */
//   }
//
// 오류: visit null InvalidArgument, 그 밖은 RewriteRecordReferences와 같다(visit의 오류 포함).
ROCKS_OBJECTSERIALIZATION_API Result<ReferenceRewriteResult>
VisitRecordReferenceSlots(Allocator& scratch, TypeRegistry& types, Span<const uint8> record,
                          ReferenceSlotVisit visit, void* user) noexcept;

// lease 타입 단위 path의 값(wireType·payload)에서 VisitRecordReferenceSlots와 같은 걷기를 한다
// (RewriteUnitReferences의 걷기 입구 — slot·오류 규칙이 같다). slot이 MapValue면 모든 자리의
// addressable이 거짓이다.
//
// 사용 예:
//   auto visited = VisitUnitReferenceSlots(allocator, types, lease, value.path.View(),
//                                          ReferenceUnitSlot::Whole, value.wireType,
//                                          value.payload.View(), &OnSlot, &state);
//
// 오류: visit null InvalidArgument, 그 밖은 RewriteUnitReferences와 같다(visit의 오류 포함).
ROCKS_OBJECTSERIALIZATION_API Result<ReferenceRewriteResult>
VisitUnitReferenceSlots(Allocator& scratch, TypeRegistry& types, const TypeLease& lease,
                        Span<const Guid> path, ReferenceUnitSlot slot, uint32 wireType,
                        Span<const uint8> payload, ReferenceSlotVisit visit, void* user) noexcept;

// ScanWireNumbers가 찾은 0이 아닌 U32 자리 값 하나를 받는 콜백이다. 실패를 돌려주면 걷기가 그
// 오류로 끝난다.
using WireNumberVisit = Result<void> (*)(uint32 value, void* user) noexcept;

// ScanWireNumbers의 결과다.
struct WireNumberScan {
    // visit에 넘긴 자리 수(0이 아닌 U32 값)다.
    usize numbers = 0;
    // 걸을 수 없는 자리 수다: Bytes 블록(수동 codec 값일 수 있다), 모르는 wire tag, 원소·Map 값
    // 자리로 자를 수 없는 wire. 그 안에 참조 번호가 있었을 수 있다.
    usize opaque = 0;
};

// 스키마 없이 wireType 값 하나(필드 값 배치 — Record wire면 Record 하나 전체)의 0이 아닌 U32
// 자리를 모두 찾아 visit에 넘긴다. 참조 wire는 U32뿐이라 U32가 없으면 참조 번호도 없다(정수 U32도
// 함께 센다 — 가를 수 없다). 내려가는 곳: Record 필드, RecordList 항목, Optional 내부, Map 값(키는
// 참조가 될 수 없어 보지 않는다), ValueArray 원소, InstancedStruct 내용, PropertyBag 묶음
// Record. Set 원소는 키라 보지
// 않는다. 프리팹 수집이 스키마로 풀 수 없는 옮긴 override payload(사라진 필드·형식 불일치·등록 해제
// 타입)를 byte 그대로 옮겨도 되는지 판정할 때
// 쓴다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.17절).
//
// 사용 예:
//   auto scanned = ScanWireNumbers(allocator, value.wireType, value.payload.View(), &Visit,
//   &state); if (scanned && scanned.Value().opaque == 0 && state.renumbered == 0) { /* byte 그대로
//   */ }
//
// 오류: visit null InvalidArgument, Record·컨테이너 손상 CorruptData, 중첩 깊이가 MaxStructDepth를
// 넘음 CapacityExceeded, visit의 오류, 할당 실패.
ROCKS_OBJECTSERIALIZATION_API Result<WireNumberScan>
ScanWireNumbers(Allocator& scratch, uint32 wireType, Span<const uint8> payload,
                WireNumberVisit visit, void* user) noexcept;

// ScanWireSoftReferences가 찾은 null이 아닌 Soft 값 하나를 받는 콜백이다. path는 콜백 동안만
// 유효하다(payload를 가리킨다). 실패를 돌려주면 걷기가 그 오류로 끝난다.
using WireSoftVisit = Result<void> (*)(AssetId asset, StringView path, void* user) noexcept;

// ScanWireSoftReferences의 결과다.
struct WireSoftScan {
    // visit에 넘긴 Soft 값 수다(같은 값이 여러 번 나오면 그만큼 센다).
    usize values = 0;
    // 걸을 수 없는 자리 수다(ScanWireNumbers와 같은 뜻 — 그 안에 Soft 값이 있었을 수 있다).
    usize opaque = 0;
};

// 스키마 없이 wireType 값 하나(Record wire면 Record 하나 전체)의 SoftObjectReference 값(asset +
// 객체 경로)을 모두 찾아 visit에 넘긴다. null 값(빈 asset·빈 경로)은 넘기지 않는다. 내려가는 곳은
// ScanWireNumbers와 같고 Set 원소와 Map 키도 본다(Soft 값은 키가 될 수 있다). 프리팹 override
// payload의 Soft 값을 레벨·prefab 저장 의존 표에 넣을 때 쓴다(Docs/Design/Prefab/
// 28-Pf7gOverrideMigration.ko.md 16.36.3절 N1).
//
// 사용 예:
//   auto scanned = ScanWireSoftReferences(allocator, value.wireType, value.payload.View(),
//                                         &AddSoftValue, &uses);
//
// 오류: visit null InvalidArgument, Record·컨테이너·Soft 값 손상 CorruptData, 중첩 깊이가
// MaxStructDepth를 넘음 CapacityExceeded, visit의 오류, 할당 실패.
ROCKS_OBJECTSERIALIZATION_API Result<WireSoftScan>
ScanWireSoftReferences(Allocator& scratch, uint32 wireType, Span<const uint8> payload,
                       WireSoftVisit visit, void* user) noexcept;

// ScanWireGuids가 찾은 0이 아닌 Guid 값 하나를 받는 콜백이다. 실패를 돌려주면 걷기가 그 오류로
// 끝난다.
using WireGuidVisit = Result<void> (*)(const Guid& value, void* user) noexcept;

// ScanWireGuids의 결과다(뜻은 WireSoftScan과 같다).
struct WireGuidScan {
    usize values = 0;
    usize opaque = 0;
};

// 스키마 없이 wireType 값 하나의 Guid wire 값(Guid·AssetId·ClassRef 필드)을 모두 찾아 visit에
// 넘긴다. 0은 넘기지 않는다. wire는 셋을 구별하지 않으므로 부른 쪽이 고른다(예: 등록한 클래스의
// TypeId인 것만). Soft 값과 Text 안의 Guid는 넘기지 않는다. 내려가는 곳과 오류는
// ScanWireSoftReferences와 같다.
//
// 사용 예(override payload가 고른 클래스 — Docs/Design/SparksRelease.ko.md 4.1.1절):
//   auto scanned = ScanWireGuids(allocator, value.wireType, value.payload.View(), &AddGuid, &out);
ROCKS_OBJECTSERIALIZATION_API Result<WireGuidScan>
ScanWireGuids(Allocator& scratch, uint32 wireType, Span<const uint8> payload, WireGuidVisit visit,
              void* user) noexcept;

// RewriteWireSoftReferences가 Soft 값 asset 하나의 새 id를 묻는 콜백이다(user는 부른 쪽이 넘긴
// 불투명 값 — World EntityRemapAssets::softAsset과 같은 차례). 바꾸지 않으면 asset을 그대로
// 돌려준다.
using WireSoftRemap = AssetId (*)(void* user, AssetId asset) noexcept;

// RewriteWireSoftReferences의 결과다.
struct WireSoftRewrite {
    // id를 바꾼 Soft 값 수다.
    usize rewritten = 0;
    // 걸을 수 없는 자리 수다(ScanWireSoftReferences와 같은 뜻 — 그 안의 Soft 값은 바꾸지 못했다).
    usize opaque = 0;
};

// ScanWireSoftReferences와 같은 곳(Set 원소·Map 키 포함)을 걸어 null이 아닌 Soft 값마다 remap이 준
// id로 payload의 asset 16 byte를 제자리에서 바꾼다(객체 경로·길이는 그대로라 byte 수가 같다).
// 묶음 복제가 프리팹 override payload 안 Soft 값을 사본 id로 고칠 때 쓴다(Docs/Design/Prefab/
// 31-GroupDuplicate.ko.md 16.39.2절 G5). Set 원소·Map 키를 바꾸면 그 컨테이너의 원소 차례는 옛
// 값 기준으로 남는다(wire는 원소 차례를 요구하지 않는다).
//
// 사용 예:
//   auto rewritten = RewriteWireSoftReferences(allocator, value.wireType, value.payload.View(),
//                                              &RemapCopy, &table);
//
// 오류: remap null InvalidArgument, 그 밖은 ScanWireSoftReferences와 같다. 실패하면 payload는
// 앞에서 바꾼 값까지 바뀐 채다(부르는 쪽이 사본에 부른다).
ROCKS_OBJECTSERIALIZATION_API Result<WireSoftRewrite>
RewriteWireSoftReferences(Allocator& scratch, uint32 wireType, Span<uint8> payload,
                          WireSoftRemap remap, void* user) noexcept;

// RewriteWireTextIds가 에셋 문구(Localized Text) id 하나의 새 id를 묻는 콜백이다(user는 부른 쪽이
// 넘긴 불투명 값). 바꾸지 않으면 id를 그대로 돌려준다. null id는 돌려주지 않는다(InvalidArgument).
using WireTextRemap = Guid (*)(void* user, Guid id) noexcept;

// RewriteWireTextIds의 결과다.
struct WireTextRewrite {
    // id를 바꾼 Text 값 수다(remap이 같은 id를 돌려준 값은 세지 않는다).
    usize rewritten = 0;
    // 걸을 수 없는 자리 수다(ScanWireSoftReferences와 같은 뜻 — 그 안의 Text는 바꾸지 못했다).
    usize opaque = 0;
};

// RewriteWireSoftReferences와 같은 곳(Set 원소·Map 키 포함)을 걸어 Text 값 가운데 에셋
// 문구(Localized)마다 remap이 준 id로 payload의 id 16 byte를 제자리에서 바꾼다(원문·sourceRevision·
// 길이는 그대로라 byte 수가 같다). 비어 있음·Invariant·CodeLiteral은 그대로다. 에셋 복제가
// 프리팹 override payload 안 Text를 사본 id로 고칠 때 쓴다(Docs/Design/LevelPackage/
// 04-CookDuplicateReferences.ko.md 4.2절 LZ5c2a2 — 리플렉션 인코딩은 payload byte 안을 보지
// 못한다).
//
// 사용 예:
//   auto rewritten = RewriteWireTextIds(allocator, value.wireType, value.payload.View(),
//                                       &DeriveCopyTextId, &copy);
//
// 오류: remap null InvalidArgument, remap이 null id를 돌려줌 InvalidArgument, Text wire 손상
// CorruptData, 그 밖은 ScanWireSoftReferences와 같다. 실패하면 payload는 앞에서 바꾼 값까지 바뀐
// 채다(부르는 쪽이 사본에 부른다).
ROCKS_OBJECTSERIALIZATION_API Result<WireTextRewrite>
RewriteWireTextIds(Allocator& scratch, uint32 wireType, Span<uint8> payload, WireTextRemap remap,
                   void* user) noexcept;

// RewriteWireRecords가 찾은 Record 하나를 받는 콜백이다. type은 Record 머리의 스키마 ID이고
// record는 그 Record 전체의 쓸 수 있는 byte다(콜백 동안만 유효). 값을 바꿀 수 있지만 byte 수와 필드
// 배치는 그대로여야 한다. 실패를 돌려주면 걷기가 그 오류로 끝난다.
using WireRecordVisit = Result<void> (*)(void* user, Guid type, Span<uint8> record) noexcept;

// RewriteWireRecords의 결과다.
struct WireRecordRewrite {
    // visit에 넘긴 Record 수다.
    usize visited = 0;
    // 걸을 수 없는 자리 수다(그 안의 Record는 넘기지 못했다). 모르는 wire tag·자를 수 없는 원소와,
    // 제자리에서 고칠 수 없는 묶음 배열(PackedRecords)이다. Bytes는 struct Record를 담지 않으므로
    // 세지 않는다.
    usize opaque = 0;
};

// 스키마 없이 wireType 값 하나(Record wire면 그 Record도)에 든 struct Record를 모두 visit에
// 넘긴다. 바깥 Record가 먼저고 그 안이 다음이다. 내려가는 곳은 ScanWireNumbers와 같다(Set 원소와
// Map 키는 struct가 될 수 없어 보지 않는다). 프리팹 배치 쿠킹이 override payload 안의 플랫폼별
// 값을 대상 프로파일의 값으로 바꿀 때 쓴다(Docs/Design/VirtualTexture 5.4절).
//
// 사용 예:
//   auto rewritten = RewriteWireRecords(allocator, value.wireType, value.payload.View(),
//                                       &ResolveRecord, &state);
//
// 오류: visit null InvalidArgument, Record·컨테이너 손상 CorruptData, 중첩 깊이가 MaxStructDepth를
// 넘음 CapacityExceeded, visit의 오류, 할당 실패. 실패하면 payload는 앞에서 바꾼 값까지 바뀐
// 채다(부르는 쪽이 사본에 부른다).
ROCKS_OBJECTSERIALIZATION_API Result<WireRecordRewrite>
RewriteWireRecords(Allocator& scratch, uint32 wireType, Span<uint8> payload, WireRecordVisit visit,
                   void* user) noexcept;

// ScanWireRecords가 찾은 Record 하나를 받는 콜백이다. type은 Record 머리의 스키마 ID이고 record는
// 그 Record 전체다(콜백 동안만 유효). 실패를 돌려주면 걷기가 그 오류로 끝난다.
using WireRecordScanVisit = Result<void> (*)(void* user, Guid type,
                                             Span<const uint8> record) noexcept;

// 이 struct의 Record를 받을지 답하는 콜백이다. 묶음 배열은 참인 struct가 구성에 있을 때만 원소를
// Record로 펼친다(원소가 수십만 개일 수 있다).
using WireRecordWants = bool (*)(void* user, Guid type) noexcept;

// ScanWireRecords의 결과다.
struct WireRecordScan {
    // visit에 넘긴 Record 수다.
    usize visited = 0;
    // 걸을 수 없는 자리 수다(모르는 wire tag·자를 수 없는 원소 — 그 안의 Record는 넘기지 못했다).
    // Bytes는 struct Record를 담지 않으므로 세지 않는다. 다른 걷기와 다르다.
    usize opaque = 0;
};

// RewriteWireRecords와 같은 곳을 읽기만 하며 걸어 struct Record를 모두 visit에 넘긴다. 저장한 값
// 안에서 어떤 struct를 찾을 때 쓴다(Docs/Design/Prefab 16.44절). wants가 있으면 참이라고 답한
// struct의 Record만 넘기고, null이면 모두 넘긴다. 묶음 배열의 원소도 태그형과 같은 byte의 Record로
// 펼쳐 넘긴다. 찾는 struct가 정해져 있으면 wants를 준다.
//
// 사용 예:
//   auto scanned = ScanWireRecords(allocator, value.wireType, value.payload.View(),
//                                  &CollectSlots, &found, &IsSlot);
//   if (scanned && scanned.Value().opaque != 0) { /* 보지 못한 자리가 있다 */ }
//
// 오류: visit null InvalidArgument, Record·컨테이너 손상 CorruptData, 중첩 깊이가 MaxStructDepth를
// 넘음 CapacityExceeded, visit의 오류, 할당 실패.
ROCKS_OBJECTSERIALIZATION_API Result<WireRecordScan>
ScanWireRecords(Allocator& scratch, uint32 wireType, Span<const uint8> payload,
                WireRecordScanVisit visit, void* user, WireRecordWants wants = nullptr) noexcept;

// ScanWirePropertyBags가 찾은 PropertyBag 값 하나를 받는 콜백이다. content는 값 내용(형식 버전 +
// 서술 + Record — ReadPropertyBagField가 읽는다)이고 콜백 동안만 유효하다. 실패를 돌려주면 걷기가
// 그 오류로 끝난다.
using WirePropertyBagVisit = Result<void> (*)(Span<const uint8> content, void* user) noexcept;

// ScanWirePropertyBags의 결과다(뜻은 WireSoftScan과 같다).
struct WirePropertyBagScan {
    usize values = 0;
    usize opaque = 0;
};

// 스키마 없이 wireType 값 하나의 PropertyBag 값을 모두 찾아 visit에 넘긴다. 빈 묶음도 넘기고, 묶음
// 안 struct에 든 묶음은 바깥 묶음 다음에 넘긴다. 내려가는 곳과 오류는 ScanWireNumbers와 같다.
// 그래프 전체의 묶음 배치가 필요하면 CollectGraphPropertyBags를 쓴다.
//
// 사용 예:
//   auto scanned = ScanWirePropertyBags(allocator, value.wireType, value.payload.View(), &AddBag,
//                                       &bags);
ROCKS_OBJECTSERIALIZATION_API Result<WirePropertyBagScan>
ScanWirePropertyBags(Allocator& scratch, uint32 wireType, Span<const uint8> payload,
                     WirePropertyBagVisit visit, void* user) noexcept;

// 저장된 필드 값 둘이 같은 값인지 본다. byte와 tag가 모두 같으면 참이다. 다르면 컨테이너
// 안까지 나란히 내려가며 견주고, 같은 배열을 한쪽은 묶음(PackedRecords)으로, 다른 쪽은
// RecordList로 저장했으면 원소마다 펼쳐 견준다. 그 밖에 byte가 다르면 거짓이다(항목 순서만 다른
// Map·Set도 거짓이다). 그래프에서 꺼낸 값과 그래프 밖에서 저장한 값을 견줄 때 byte 비교 대신 쓴다.
//
// 사용 예:
//   auto same = SameWireValue(allocator, before.wireType, before.payload, after.wireType,
//                             after.payload);
//   if (!same) { return Result<void>::Failure(same.Error()); }
//
// 오류: Record·컨테이너 손상 CorruptData, 중첩 깊이가 MaxStructDepth를 넘음 CapacityExceeded, 할당
// 실패.
ROCKS_OBJECTSERIALIZATION_API Result<bool> SameWireValue(Allocator& scratch, uint32 leftWire,
                                                         Span<const uint8> left, uint32 rightWire,
                                                         Span<const uint8> right) noexcept;

// ScanWireTexts가 찾은 에셋 문구(Localized)·코드 문구(CodeLiteral) Text 값 하나를 받는 콜백이다.
// value의 원문·키는 payload를 가리키는 view라 콜백 동안만 유효하다(id는 값이다). 실패를 돌려주면
// 걷기가 그 오류로 끝난다. 값을 읽으려면 부르는 쪽이 <Serialization/TextWire.h>를 include한다(이
// 헤더는 전방 선언만 한다).
using WireTextVisit = Result<void> (*)(void* user, const TextWireValue& value) noexcept;

// ScanWireTexts의 결과다.
struct WireTextScan {
    // visit에 넘긴 Text 값 수다.
    usize visited = 0;
    // 걸을 수 없는 자리 수다(ScanWireNumbers와 같은 뜻 — Bytes wire·모르는 wire tag·자를 수 없는
    // 원소, 그 안의 Text는 보지 못했다). 리플렉션 byte 배열·digest도 Bytes wire라 여기에 든다.
    usize opaque = 0;
};

// RewriteWireTextIds와 같은 곳(Set 원소·Map 키 포함)을 읽기만 하며 걸어 Text 값 가운데 에셋
// 문구(Localized)와 코드 문구(CodeLiteral)마다 visit을 부른다. 비어 있음·Invariant는 넘기지 않는다.
// payload를 바꾸지 않는다. text-sync가 프리팹 override payload 안 문구를 모을 때 쓴다
// (Docs/Design/Localization 7.3절 "LZ5c3d2a 구현 규칙" — 리플렉션 순회는 payload byte 안을 보지
// 못한다).
//
// 사용 예:
//   auto scanned = ScanWireTexts(allocator, value.wireType, value.payload.View(), &CollectText,
//                                &collected);
//   if (scanned && scanned.Value().opaque != 0) { /* 보지 못한 자리가 있다 */ }
//
// 오류: visit null InvalidArgument, visit의 실패(그 오류), Text wire·Record·컨테이너 손상
// CorruptData, 중첩 깊이 한도 CapacityExceeded, 할당 실패 OutOfMemory.
ROCKS_OBJECTSERIALIZATION_API Result<WireTextScan>
ScanWireTexts(Allocator& scratch, uint32 wireType, Span<const uint8> payload, WireTextVisit visit,
              void* user) noexcept;

} // namespace rocks
