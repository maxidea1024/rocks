#pragma once

#include <ObjectSerialization/ObjectGraph.h>

// staged 객체 하나에 부분 Record를 쓰는 일과 단위 하나를 부분 Record로 감싸는 일이다(Docs/Design/
// Prefab/10-Pf4Override.ko.md 13.4절). 프리팹 spawn이 override 값 항목과 추가 노드 Record를 Stage의
// staged 객체에 쓸 때 쓴다. 필드 해석은 그래프 로드와 같은 생성 codec이다(참조·Registry 컨테이너·
// InstancedStruct·Optional·struct 제자리 해석을 그대로 한다).
namespace rocks {

// 부분 Record 안 참조 값(U32 wire) 하나를 handle로 바꾸는 콜백이다. wire는 0이 아닌 저장 값이다(0은
// 콜백 없이 null). weak이면 약한 참조 출현이다. null handle을 돌려주면 그 참조는 null이다. 받지
// 않는 번호(범위 밖)는 CorruptData를 돌려준다. 실패를 돌려주면 적용이 대상에 쓰기 전에 그 오류로
// 끝난다. 건너뛰는 값(FieldDecodePolicy::skippedFlags)의 참조에는 부르지 않는다.
struct PartialRecordReferences {
    Result<ObjectHandle> (*resolve)(uint32 wire, bool weak, void* user) noexcept = nullptr;
    void* user = nullptr;
};

// ApplyPartialRecord 옵션이다.
struct PartialRecordOptions {
    // 값 한도·작업량이다(그래프 로드와 같은 뜻 — maxBytes는 Record 전체 byte).
    ObjectGraphLimits limits;
    // 해석 정책이다. Cooked spawn은 skippedFlags에 EditorOnly를 둔다(편집기에서 모은 payload 안의
    // EditorOnly 멤버를 거부하지 않고 건너뛴다 — Docs/Design/Prefab 13.2절 P4-D12).
    FieldDecodePolicy policy;
    // 진단을 받는다. 값을 바꾸거나 모르는 내용을 건너뛰는 정책(undeclaredEnum ReportAndDefault·
    // newerVersion LoadNewerSkippingUnknown)이면 있어야 한다.
    FieldCodecHooks* hooks = nullptr;
};

// staged(이 트랜잭션의 공개 전 객체)에 record(그 객체 타입의 Record — schema = 타입, 버전 = 지금
// 스키마 버전)의 필드·멤버만 쓴다. Record에 없는 필드·struct 멤버는 그대로 둔다(누락 = 그대로).
// 두 단계로 한다: 1단계는 대상에 닿지 않고 모든 필드를 검증하며 참조를 콜백으로 풀어 대상 형식을
// 확인하고, 2단계가 staged 쓰기를 한다. 1단계에서 실패하면 대상은 바뀌지 않는다. 2단계 실패(할당
// 실패 등)는 트랜잭션을 그 오류로 고정한다. Required 검사는 하지 않는다(Stage가 한다). Registry
// 소유 스레드의 트랜잭션 안에서 부른다. allocator는 검증 색인·기록 같은 임시 메모리다.
//
// 사용 예(프리팹 값 항목 하나 — 참조 번호는 노드 주소 번호):
//   auto unit = MakeUnitRecord(allocator, lease, entry.path, entry.wireType, entry.payload, 0);
//   if (!unit) { return Result<void>::Failure(unit.Error()); }
//   PartialRecordReferences references;
//   references.resolve = [](uint32 wire, bool, void* user) noexcept -> Result<ObjectHandle> {
//       return static_cast<NodeHandles*>(user)->Resolve(wire);   // 범위 밖은 CorruptData
//   };
//   references.user = &handles;
//   auto applied = ApplyPartialRecord(allocator, transaction, node, unit.Value().record.View(),
//                                    references);
//
// 오류: resolve null·옵션 한도 0·hooks 없는 진단 정책·skippedFlags와 제외·포함 필터 겹침
// InvalidArgument, 트랜잭션 상태·접근 오류(그대로), staged가 이 트랜잭션의 공개 전 객체가 아님
// StaleHandle, Record schema·버전이 타입과 다름 InvalidArgument, 소유 목록 필드
// (TypeSchema::subobjectListField)·이벤트 필드 InvalidArgument, Transient 필드 Unsupported,
// 제외·포함 필터 밖 필드 CorruptData, 모르는 필드는 unknownField 정책(Reject면 CorruptData — 에디터
// 데이터를 뺀 빌드의 EditorOnly 필드는 조용히 건너뛴다), 값 wire·해석 오류(TypeMismatch·CorruptData
// 등), 콜백 오류(그대로), 다른 Registry의 참조 대상 WrongContext(weak도), 강한 참조 대상이 죽음
// StaleHandle(죽은 weak 대상은 null로 쓴다), 기대 형식 다름 TypeMismatch, 한도
// CapacityExceeded, 할당 실패.
ROCKS_OBJECTSERIALIZATION_API Result<void>
ApplyPartialRecord(Allocator& allocator, ConstructionContext& transaction, ObjectHandle staged,
                   Span<const uint8> record, const PartialRecordReferences& references,
                   const PartialRecordOptions& options = {}) noexcept;

// 단위 하나를 감싼 부분 Record다(MakeUnitRecord). skipped면 record는 비었고 적용하지 않는다.
struct UnitRecord {
    explicit UnitRecord(Allocator& allocator) noexcept : record(allocator) {
    }

    bool skipped = false;
    // 경로 위 유효 플래그의 합이다(FieldFlags 비트). skipped면 건너뛰게 한 단계까지이고(에디터
    // 데이터를 뺀 빌드의 EditorOnly 단계면 EditorOnly를 더한다), 아니면 경로 전체다. 호출자가 어느
    // 플래그 때문에 건너뛰었는지 가른다(예: 복제 제외는 거부, EditorOnly는 조용히 넘김).
    uint32 flags = 0;
    Array<uint8> record;
};

// lease 타입의 단위 path(필드 ID 사슬 — 최상위 필드, 그 뒤는 비Atomic struct 멤버)의 값
// (wireType·payload)을 단위까지 중첩 struct Record로 감싼 부분 Record(schema = 객체 타입, 버전 =
// 지금 스키마 버전, 중첩 Record는 그 struct의 지금 버전)로 만든다. 감싸기 전에 경로를 스키마로
// 푼다: codec은 Record의 모르는 멤버를 조용히 넘기므로 사라진 단계를 여기서 잡는다. 단계의 유효
// 플래그(경로 위 플래그의 합)가 skippedFlags와 겹치거나, 에디터 데이터를 뺀 빌드에서 단계가
// EditorOnly 필드면 skipped(적용 안 함 — Cooked의 EditorOnly 경로)다. payload는 검사하지 않는다
// (ApplyPartialRecord가 검증한다).
//
// 사용 예:
//   auto made = MakeUnitRecord(allocator, lease, path, found.wireType, found.payload, skipped);
//   if (made && !made.Value().skipped) { /* ApplyPartialRecord(..., made.Value().record.View()) */
//   }
//
// 오류: 빈 path·MaxPropertyPathSteps 초과 InvalidArgument, 없는 단계 NotFound, 중간 단계가 비Atomic
// 단일 struct가 아님·끝이 비Atomic struct(단위가 아님)·이벤트·Transient·소유 목록 필드
// InvalidArgument, 끝 필드의 스키마 wire와 다른 wireType TypeMismatch, 스키마 wire를 정할 수 없는
// 필드 Unsupported, 할당 실패.
ROCKS_OBJECTSERIALIZATION_API Result<UnitRecord>
MakeUnitRecord(Allocator& allocator, const TypeLease& lease, Span<const Guid> path, uint32 wireType,
               Span<const uint8> payload, uint32 skippedFlags) noexcept;

// objects(이 트랜잭션의 공개 전 객체 — null은 넘긴다)의 Required 실효 값을 graph 로드 2c와 같은
// 검사 모드 encode로 본다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.6.3절 — 프리팹 spawn이 그래프
// 밖에서 만든 추가 노드). null인 Required 위치마다 hooks->Report(RequiredMissing)가 한 번
// 오고(진단의 objectIndex는 objects 위치) 거부는 hooks가 정한다(실패를 돌려주면 그 오류로 끝난다).
// policy의 excludedFlags·skippedFlags(와 Transient) 필드는 보지 않는다. hooks가 null이면 아무것도
// 하지 않는다. 검사 동안 트랜잭션에 검사 중 표시가 선다(그 트랜잭션의 쓰기·Commit Busy — 끝나면
// 내린다). 객체 Registry 소유 스레드에서 부른다. allocator는 검사 writer 임시 메모리다.
//
// 사용 예(추가 노드를 만들고 값을 쓴 뒤):
//   if (auto checked = CheckStagedRequired(allocator, transaction, added.View(), policy, &hooks);
//       !checked) {
//       return checked;   // hook이 RequiredMissing을 실패로 바꿨다
//   }
//
// 오류: 객체 규칙(ConstructionContext::AcquireType — 이 트랜잭션의 공개 전·생존 객체가 아님
// StaleHandle 등), hook 실패(그 오류), readStaged 없는 수동 Required 필드 Unsupported, 할당 실패,
// encode 오류.
ROCKS_OBJECTSERIALIZATION_API Result<void> CheckStagedRequired(Allocator& allocator,
                                                               ConstructionContext& transaction,
                                                               Span<const ObjectHandle> objects,
                                                               const FieldDecodePolicy& policy,
                                                               FieldCodecHooks* hooks) noexcept;

} // namespace rocks
