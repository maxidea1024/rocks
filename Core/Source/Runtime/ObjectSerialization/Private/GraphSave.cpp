#include "GraphSaveInternal.h"

#include "GraphEvents.h"

#include <Base/NumericLimits.h>
#include <Object/OverrideSet.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/TextWire.h>
#include <Serialization/ValueArray.h>

namespace rocks::graph_detail {

// 저장 결과를 만드는 내부 통로다(ObjectGraphSaveResult의 생성자는 비공개다).
struct SaveResultAccess {
    static ObjectGraphSaveResult Make(Array<uint8>&& bytes, Array<ObjectHandle>&& nodes,
                                      Array<GraphExternal>&& externals, Array<uint32>&& positions,
                                      uint32 maxExternalReferences) noexcept {
        return ObjectGraphSaveResult(Move(bytes), Move(nodes), Move(externals), Move(positions),
                                     maxExternalReferences);
    }
};

Result<void>
GraphEncodeContext::WriteReferenceWire(ArchiveWriter& out, ObjectHandle target,
                                       const ReferenceExpectation& expectation) noexcept {
    if (target == ObjectHandle{}) {
        return out.WriteU32(0);
    }

    if (target.IsNull()) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (auto spent = budget_.Spend(1); !spent) {
        return spent;
    }

    // 집합 노드·Import한 외부 대상이면 그 lease로 검사하고, 아니면 대상 타입을 열어(생존·문맥 검사
    // 포함) 검사가 끝난 뒤 정책대로 처리한다.
    uint32 local = 0;
    uint32 slot = 0;
    TypeLease discovered;
    const TypeLease* actual = &discovered;
    const uint32* found = locals_.Find(target);
    if (!found && externalPolicy_ == GraphExternalPolicy::Admit) {
        if (auto spent = budget_.Spend(1); !spent) {
            return spent;
        }

        if (const uint32* imported = slots_.Find(target)) {
            slot = *imported;
        }
    }

    if (found || slot != 0) {
        // 캐시에 맞아도 참조마다 lease 없는 O(1) 생존 조회를 한다 — 참조마다 AcquireType을
        // 부르는 것과 같은 판정이다(무효·재사용 handle은 StaleHandle, 논리 파괴·cutoff는
        // Destroyed, 문맥·종료·재진입 오류는 그대로).
        auto lifecycle = registry_.InspectLifecycle(access_, target);
        if (!lifecycle) {
            return Result<void>::Failure(lifecycle.Error());
        }

        if (lifecycle.Value() != ObjectLifecycle::Alive) {
            return Result<void>::Failure(ErrorCode::Destroyed);
        }

        if (found) {
            local = *found;
            actual = &nodes_[local - 1].lease;
        } else {
            actual = &externalLeases_[slot - 1];
        }
    } else {
        auto acquired = registry_.AcquireType(access_, target);
        if (!acquired) {
            return Result<void>::Failure(acquired.Error());
        }

        discovered = Move(acquired.Value());
    }

    // Registry setter와 같은 native 상속 계약이다. 선언 타입의 파생 객체와 schema ID가 다른
    // 별명 등록도 허용한다. 정적 thunk의 대상 타입도 함께 만족해야 한다.
    if (expectation.staticNative && !actual->IsNativeA(expectation.staticNative)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (expectation.schemaType != Guid{}) {
        auto expected = ExpectedLease(expectation.schemaType);
        if (!expected) {
            return Result<void>::Failure(expected.Error());
        }

        if (!actual->SatisfiesReference(*expected.Value())) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    // 저장 불가 대상(Exclude)은 외부 정책과 무관하게 null + 진단이다(집합 노드는 저장 전에 거부했다
    // — 리플렉션 B9h2).
    if (local == 0) {
        auto unsaveable = WriteUnsaveable(out, target, *actual, true);
        if (!unsaveable || unsaveable.Value()) {
            return unsaveable ? Result<void>::Success() : Result<void>::Failure(unsaveable.Error());
        }
    }

    if (local != 0) {
        return out.WriteU32(local);
    }

    if (slot != 0) {
        // weak import로만 들어온 slot의 강한 출현은 hook 허락을 거친다(weak Import는 묻지
        // 않았다 — GraphWeakExternalPolicy). Null이면 이번 값만 null이고 다음 출현에 다시 묻는다.
        if (externals_[slot - 1].weakOnly) {
            auto admitted =
                AdmitExternalReference(target, actual->Id(), expectation.schemaType, slot);
            if (!admitted) {
                return Result<void>::Failure(admitted.Error());
            }

            if (admitted.Value() == ExternalAdmission::Reject) {
                return RejectExternal();
            }

            if (admitted.Value() == ExternalAdmission::Null) {
                if (auto reported = Report(FieldDiagnosticKind::ExternalReference, 1); !reported) {
                    return reported;
                }

                if (auto required = CheckRequired(true); !required) {
                    return required;
                }

                return out.WriteU32(0);
            }

            if (admitted.Value() != ExternalAdmission::Import) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        return WriteImported(out, slot);
    }

    switch (externalPolicy_) {
    case GraphExternalPolicy::Reject:
        break;
    case GraphExternalPolicy::Admit:
        return AdmitExternal(out, target, Move(discovered), expectation);
    case GraphExternalPolicy::Include: {
        auto added = IncludeNode(target, Move(discovered));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        return out.WriteU32(added.Value());
    }
    }

    return RejectExternal();
}

// weak 참조 하나다(Docs/Design/ReflectionExtensions.ko.md 5.1절): null·비정규 null·죽은 대상
// (StaleHandle·Destroyed — 회수·재사용·논리 파괴·cutoff)은 진단 없이
// 0이다(GraphWeakExternalPolicy:: Import면 집합 밖 죽은 대상은 타입 없는 import다 — ImportWeak).
// 살아 있으면 강한 참조와 같은 기대 형식 검사(TypeMismatch) 뒤 집합 안이면 local ID, 밖이면
// WriteExternalWeak다. 다른 Registry의 handle은 WrongContext(정책·hook 질의 전)이고
// 접근·문맥·종료·재진입 오류는 그대로 돌려준다 — weak 값이 잘못된 문맥을 가리키는 것은 정상 상태가
// 아니다. slot 캐시(강한 참조가 Import한 대상)는 보지 않는다.
Result<void>
GraphEncodeContext::WriteWeakReferenceWire(ArchiveWriter& out, ObjectHandle target,
                                           const ReferenceExpectation& expectation) noexcept {
    if (target.IsNull()) {
        return out.WriteU32(0);
    }

    // 다른 Registry의 handle은 정책·hook 질의 전에 WrongContext다(조회 API는 그것을 회수된 handle과
    // 같은 StaleHandle로 알리므로 먼저 가른다 — 조용한 null로 잃지 않는다).
    if (!registry_.OwnsHandle(target)) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (auto spent = budget_.Spend(1); !spent) {
        return spent;
    }

    const auto dead = [](ErrorCode code) noexcept {
        return code == ErrorCode::StaleHandle || code == ErrorCode::Destroyed;
    };
    TypeLease discovered;
    const TypeLease* actual = &discovered;
    const uint32* found = locals_.Find(target);
    if (found) {
        // 집합 노드도 참조마다 lease 없는 생존 조회를 한다(강한 참조와 같다). 죽었으면 null이다 —
        // 그 노드 자신은 마지막 생존 재확인에서 저장을 실패시킨다.
        auto lifecycle = registry_.InspectLifecycle(access_, target);
        if (!lifecycle) {
            return dead(lifecycle.Error()) ? out.WriteU32(0)
                                           : Result<void>::Failure(lifecycle.Error());
        }

        if (lifecycle.Value() != ObjectLifecycle::Alive) {
            return out.WriteU32(0);
        }

        actual = &nodes_[*found - 1].lease;
    } else {
        auto acquired = registry_.AcquireType(access_, target);
        if (!acquired) {
            if (!dead(acquired.Error())) {
                return Result<void>::Failure(acquired.Error());
            }

            return importWeak_ ? ImportWeak(out, target, TypeLease{}) : out.WriteU32(0);
        }

        discovered = Move(acquired.Value());
    }

    if (expectation.staticNative && !actual->IsNativeA(expectation.staticNative)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (expectation.schemaType != Guid{}) {
        auto expected = ExpectedLease(expectation.schemaType);
        if (!expected) {
            return Result<void>::Failure(expected.Error());
        }

        if (!actual->SatisfiesReference(*expected.Value())) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    if (found) {
        return out.WriteU32(*found);
    }

    auto unsaveable = WriteUnsaveable(out, target, *actual, false);
    if (!unsaveable || unsaveable.Value()) {
        return unsaveable ? Result<void>::Success() : Result<void>::Failure(unsaveable.Error());
    }

    if (importWeak_) {
        return ImportWeak(out, target, Move(discovered));
    }

    return WriteExternalWeak(out, target, discovered, expectation);
}

Result<bool> GraphEncodeContext::WriteUnsaveable(ArchiveWriter& out, ObjectHandle target,
                                                 const TypeLease& actual, bool strong) noexcept {
    if (!excludeUnsaveable_) {
        return Result<bool>::Success(false);
    }

    // 대상과 Outer 사슬(집합 노드에 닿기 전까지)에서 저장 불가 클래스·Runtime 출처를 찾는다
    // (Docs/Design/Prefab 14.4절 — 클래스 이유가 같은 객체의 출처보다 앞선다).
    uint32 flags = actual.Schema().flags & unsaveableMask_;
    bool runtime = false;
    for (ObjectHandle current = target;;) {
        if (flags == 0) {
            auto origin = registry_.GetOrigin(access_, current);
            if (!origin) {
                return Result<bool>::Failure(origin.Error());
            }

            runtime = origin.Value() == ObjectOrigin::Runtime;
        }

        if (flags != 0 || runtime) {
            break;
        }

        auto outer = registry_.GetOuter(access_, current);
        if (!outer) {
            return Result<bool>::Failure(outer.Error());
        }

        current = outer.Value();
        if (current == ObjectHandle{} || locals_.Find(current)) {
            break;
        }

        if (auto spent = budget_.Spend(1); !spent) {
            return Result<bool>::Failure(spent.Error());
        }

        auto type = registry_.AcquireType(access_, current);
        if (!type) {
            return Result<bool>::Failure(type.Error());
        }

        flags = type.Value().Schema().flags & unsaveableMask_;
    }

    if (flags == 0 && !runtime) {
        return Result<bool>::Success(false);
    }

    const int64 reason = flags == 0 ? RuntimeOriginReason
                         : (flags & static_cast<uint32>(TypeFlags::Transient)) != 0  ? 3
                         : (flags & static_cast<uint32>(TypeFlags::Deprecated)) != 0 ? 4
                                                                                     : 5;
    if (auto reported = Report(FieldDiagnosticKind::ExternalReference, reason); !reported) {
        return Result<bool>::Failure(reported.Error());
    }

    if (strong) {
        if (auto required = CheckRequired(true); !required) {
            return Result<bool>::Failure(required.Error());
        }
    }

    if (auto written = out.WriteU32(0); !written) {
        return Result<bool>::Failure(written.Error());
    }

    return Result<bool>::Success(true);
}

// 기대 TypeId의 등록 타입 lease다(저장 끝까지 캐시에 쥔다). 조회·삽입마다 작업량 1이다.
Result<const TypeLease*> GraphEncodeContext::ExpectedLease(TypeId type) noexcept {
    if (auto spent = budget_.Spend(1); !spent) {
        return Result<const TypeLease*>::Failure(spent.Error());
    }

    if (const TypeLease* cached = expected_.Find(type)) {
        return Result<const TypeLease*>::Success(cached);
    }

    auto acquired = registry_.AcquireReferenceTargetType(access_, type);
    if (!acquired) {
        return Result<const TypeLease*>::Failure(acquired.Error());
    }

    if (auto spent = budget_.Spend(1); !spent) {
        return Result<const TypeLease*>::Failure(spent.Error());
    }

    if (auto inserted = expected_.Insert(type, Move(acquired.Value())); !inserted) {
        return Result<const TypeLease*>::Failure(inserted.Error());
    }

    return Result<const TypeLease*>::Success(expected_.Find(type));
}

Result<void> GraphEncodeContext::BeginBaseline(const TypeSchema& schema, Span<const uint8> record,
                                               const OverrideSet* overrides) noexcept {
    auto reader = RecordReader::Open(allocator_, record, schema.id, schema.version, schema.version,
                                     budget_.Record());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (auto reserved = baselines_.TryReserve(baselines_.Size() + 1); !reserved) {
        return reserved;
    }

    (void)baselines_.TryPushBack(BaselineLevel(nullptr, Move(reader.Value())));
    overrides_ = overrides;
    return Result<void>::Success();
}

void GraphEncodeContext::EndBaseline() noexcept {
    baselines_.Clear();
    overrides_ = nullptr;
    forcedFirst_ = Guid{};
    forcedSecond_ = Guid{};
}

Result<bool> GraphEncodeContext::BeginStructBaseline() noexcept {
    const FieldCodecFrame* frame = Current();
    if (baselines_.IsEmpty() || frame == nullptr || frame->index != FieldCodecFrame::NoIndex ||
        frame->field == nullptr || frame->field->value.kind != ValueKind::Struct ||
        frame->structure.IsEmpty() || frame->structure.IsAtomic()) {
        return Result<bool>::Success(false);
    }

    // 기준 사슬 맨 위가 바로 바깥 위치여야 한다(원소·InstancedStruct 내용·다른 struct의 멤버는
    // 기준이 없다).
    BaselineLevel& top = baselines_[baselines_.Size() - 1];
    if (top.frame != frame->parent) {
        return Result<bool>::Success(false);
    }

    auto found = top.reader.Find(frame->field->id);
    if (!found) {
        // 기준 레코드에 없는 위치(그 구성에서 제외)는 기준 없이 쓴다.
        return found.Error() == ErrorCode::NotFound ? Result<bool>::Success(false)
                                                    : Result<bool>::Failure(found.Error());
    }

    const TypeSchema& schema = frame->structure.Schema();
    auto nested = top.reader.OpenRecordField(allocator_, found.Value(), schema.id, schema.version,
                                             schema.version, budget_.RemainingFields());
    if (!nested) {
        return Result<bool>::Failure(nested.Error());
    }

    if (auto reserved = baselines_.TryReserve(baselines_.Size() + 1); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    (void)baselines_.TryPushBack(BaselineLevel(frame, Move(nested.Value())));
    return Result<bool>::Success(true);
}

void GraphEncodeContext::EndStructBaseline() noexcept {
    if (!baselines_.IsEmpty()) {
        (void)baselines_.TryRemoveAt(baselines_.Size() - 1);
    }
}

Result<bool> GraphEncodeContext::OmitCurrent(uint32 wire, Span<const uint8> payload,
                                             const FieldEncodeMark& mark) noexcept {
    auto omitted = MatchesBaseline(wire, payload, mark);
    if (omitted && omitted.Value()) {
        packedArrays_ = mark.packedArrays;
    }

    return omitted;
}

Result<bool> GraphEncodeContext::MatchesBaseline(uint32 wire, Span<const uint8> payload,
                                                 const FieldEncodeMark& mark) noexcept {
    const FieldCodecFrame* frame = Current();
    if (baselines_.IsEmpty() || frame == nullptr || frame->field == nullptr ||
        frame->index != FieldCodecFrame::NoIndex) {
        return Result<bool>::Success(false);
    }

    BaselineLevel& top = baselines_[baselines_.Size() - 1];
    // 바로 바깥이 기준 사슬 맨 위인 위치만 비교한다. 그 값을 쓰는 동안 외부 참조 위치·weak 지연
    // 항목이 늘었으면(Include weak 자리값 0 포함) byte가 같아도 쓴다(A5b 교차 검증 필수 1).
    if (top.frame != frame->parent || Mark().references != mark.references) {
        return Result<bool>::Success(false);
    }

    // 멤버 비교로 쓴 struct 값은 남은 멤버가 없을 때 생략한다(잎 override는 멤버로 남는다).
    const FieldSchema& field = *frame->field;
    if (field.value.kind == ValueKind::Struct && !frame->structure.IsEmpty() &&
        !frame->structure.IsAtomic()) {
        auto found = top.reader.Find(field.id);
        if (!found) {
            return found.Error() == ErrorCode::NotFound ? Result<bool>::Success(false)
                                                        : Result<bool>::Failure(found.Error());
        }

        auto header = ReadRecordHeader(payload);
        if (!header) {
            return Result<bool>::Failure(header.Error());
        }

        return Result<bool>::Success(header.Value().fieldCount == 0);
    }

    if (field.id != Guid{} && (field.id == forcedFirst_ || field.id == forcedSecond_)) {
        return Result<bool>::Success(false);
    }

    if (overrides_ != nullptr) {
        PathStep steps[MaxPropertyPathSteps];
        if (overrides_->Contains(BuildPath(steps))) {
            return Result<bool>::Success(false);
        }
    }

    auto found = top.reader.Find(field.id);
    if (!found) {
        return found.Error() == ErrorCode::NotFound ? Result<bool>::Success(false)
                                                    : Result<bool>::Failure(found.Error());
    }

    // 기본값 레코드는 묶지 않으므로 묶음이 든 값은 바깥 tag와 무관하게 형식 차이를 풀어 견준다.
    const FieldView& base = found.Value();
    if (packedArrays_ != mark.packedArrays) {
        return SameWireValue(allocator_, base.wireType, base.payload, wire, payload);
    }

    if (base.wireType != wire || base.payload.Size() != payload.Size()) {
        return Result<bool>::Success(false);
    }

    for (usize index = 0; index < payload.Size(); ++index) {
        if (base.payload[index] != payload[index]) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

// 기준 Text 배열을 열 때의 원소 수 상한이다(기준 레코드는 이 저장이 만든 byte다 — 원소 수는
// 레코드 예산이 막는다).
constexpr uint32 BaselineTextArrayMaxCount = NumericLimits<uint32>::Max();

Result<bool> GraphEncodeContext::BaselineHoldsTextId(Guid id) noexcept {
    const FieldCodecFrame* frame = Current();
    if (baselines_.IsEmpty() || frame == nullptr || frame->field == nullptr) {
        return Result<bool>::Success(false);
    }

    // 기준 비교가 일어나는 자리(바로 바깥이 기준 사슬 맨 위 — OmitCurrent와 같은 조건)만 본다.
    BaselineLevel& top = baselines_[baselines_.Size() - 1];
    if (top.frame != frame->parent) {
        return Result<bool>::Success(false);
    }

    auto found = top.reader.Find(frame->field->id);
    if (!found) {
        return found.Error() == ErrorCode::NotFound ? Result<bool>::Success(false)
                                                    : Result<bool>::Failure(found.Error());
    }

    // 단일 Text 값은 그 값, Text 배열 원소는 기준 배열의 같은 번째 원소와 견준다. Map 값 등 다른
    // 자리는 기준을 보지 않는다(Docs/Design/Localization 6.4절 "LZ5c2 구현 규칙").
    const FieldView& base = found.Value();
    if (frame->index == FieldCodecFrame::NoIndex) {
        if (base.wireType != static_cast<uint32>(WireType::Text)) {
            return Result<bool>::Success(false);
        }

        auto reader = top.reader.OpenValue(base);
        if (!reader) {
            return Result<bool>::Failure(reader.Error());
        }

        auto value = ReadTextWire(reader.Value());
        if (!value) {
            return Result<bool>::Failure(value.Error());
        }

        return Result<bool>::Success(value.Value().form == TextWireForm::Localized &&
                                     value.Value().textId == id);
    }

    if (base.wireType != static_cast<uint32>(WireType::ValueArray)) {
        return Result<bool>::Success(false);
    }

    auto array =
        ValueArrayReader::OpenField(top.reader, base, WireType::Text, BaselineTextArrayMaxCount);
    if (!array) {
        return Result<bool>::Failure(array.Error());
    }

    if (frame->index >= array.Value().Count()) {
        return Result<bool>::Success(false);
    }

    for (uint32 index = 0;; ++index) {
        auto value = ReadTextWire(array.Value().Elements());
        if (!value) {
            return Result<bool>::Failure(value.Error());
        }

        if (index == frame->index) {
            return Result<bool>::Success(value.Value().form == TextWireForm::Localized &&
                                         value.Value().textId == id);
        }
    }
}

// TLV 하나의 머리 byte다(id 16 + wire 4 + 길이 8 — Record.h).
constexpr usize FieldHeaderBytes = 28;

Result<void> EncodeObjectFields(Allocator& allocator, ObjectRegistry* registry,
                                const ObjectAccessContext& access, ObjectHandle handle,
                                Budget& budget, usize maxFieldBytes, FieldEncodeContext& context,
                                RecordBuilder& record, ObjectFieldSink& sink, usize& payloadBytes,
                                Span<const bool> visit) noexcept {
    const auto& schema = sink.Lease().Schema();
    for (usize fieldIndex = 0; fieldIndex < schema.fields.Size(); ++fieldIndex) {
        // 참조만 저장(LP3f): 객체 참조를 담을 수 없는 필드는 encode하지 않는다.
        if (!visit.IsEmpty() && !visit[fieldIndex]) {
            continue;
        }

        const auto& field = schema.fields[fieldIndex];
        // 이벤트 필드는 값이 아니라 바인딩 기록으로 쓴다(Docs/Design/EventReflection.ko.md
        // ED19·ED20). 클래스 기본값 레코드(Registry 없음 — 원본 인스턴스)와 Required 검사는
        // 이벤트를 보지 않는다.
        const bool event = IsEventField(field);
        if (event &&
            (registry == nullptr || context.IsRequiredCheck() || !context.WritesEventBindings())) {
            continue;
        }

        // 최상위 필드의 declaringType은 객체 타입이다(상속 필드도 펼친 스키마로 다룬다).
        const TypeLease& type = sink.Lease();
        FieldScope scope(context, field, schema.id, type.FieldEnum(fieldIndex),
                         type.FieldStruct(fieldIndex), FieldCodecFrame::NoIndex,
                         type.FieldKeyEnum(fieldIndex));
        // Transient 참조는 GC 수명에는 참여하지만 저장 그래프에는 참여하지 않는다.
        if (context.ExcludesCurrent()) {
            continue;
        }

        const RuntimeFieldOps* fieldOps = nullptr;
        const RuntimeEventOps* eventOps = nullptr;
        if (event) {
            eventOps = type.EventOps(fieldIndex);
            if (eventOps == nullptr) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        } else {
            auto accessor = FindOps(type, field.id, budget);
            if (!accessor) {
                return Result<void>::Failure(accessor.Error());
            }

            fieldOps = accessor.Value();
        }

        auto spent = budget.Spend(1);
        if (!spent) {
            return spent;
        }

        ArchiveLimits fieldLimits = budget.Archive();
        fieldLimits.maxTotalBytes = maxFieldBytes;
        ArchiveWriter encoded(allocator, fieldLimits);
        const FieldEncodeMark mark = context.Mark();
        sink.BeginField(encoded);
        bool written = true;
        auto wire = event ? EncodeEventBindings(*eventOps, *registry, access, handle, encoded,
                                                context, allocator, written)
                          : fieldOps->encode(*fieldOps, registry, access, handle, encoded, context);
        sink.EndField();
        if (!wire) {
            return Result<void>::Failure(wire.Error());
        }

        // 바인딩이 없는 이벤트 필드는 쓰지 않는다(ED19).
        if (!written) {
            continue;
        }

        // codec이 스키마 필드의 wire(배열은 원소에 따라 ValueArray, RecordList나 PackedRecords)를
        // 썼는지 다시 확인한다(이벤트 필드는 바인딩 기록 RecordList).
        const bool accepted =
            event ? wire.Value() == static_cast<uint32>(WireType::RecordList)
                  : detail::FieldAcceptsWire(field, wire.Value(), context.ReferenceWireType());
        if (!accepted) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        // encode 작업량은 생략하는 값도 청구한다(기준과 같은 큰 값이 작업량 한도를 비켜 가지 않게).
        spent = budget.Spend(encoded.WorkUsed());
        if (!spent) {
            return spent;
        }

        // 차이 쓰기(A5b): 기준과 같으면 Record에 더하지 않는다(위치·지연 항목이 늘지 않은 값만).
        auto omit = context.OmitCurrent(wire.Value(), encoded.View(), mark);
        if (!omit) {
            return Result<void>::Failure(omit.Error());
        }

        if (omit.Value()) {
            continue;
        }

        usize appended = 0;
        if (!TryAdd(FieldHeaderBytes, encoded.ByteCount(), appended)) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        // builder의 실제 작업(복사, 성장할 때만 기존 byte 이동, id 중복 검사)을 청구한다.
        const uint64 builderBefore = record.WorkUsed();
        auto added = record.AddField(field.id, wire.Value(), encoded.View());
        if (!added) {
            return added;
        }

        spent = budget.Spend(record.WorkUsed() - builderBefore);
        if (!spent) {
            return spent;
        }

        if (auto noted = sink.FieldAdded(record.LastFieldPayloadOffset()); !noted) {
            return noted;
        }

        if (!TryAdd(payloadBytes, appended, payloadBytes)) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }
    }

    return Result<void>::Success();
}

Guid FindSubobjectEntry(const TypeSchema& owner, StringView name) noexcept {
    for (const SubobjectSchema& entry : owner.subobjects) {
        for (const FieldSchema& field : owner.fields) {
            const Span<const char> fieldName = EffectiveToolName(field);
            if (field.id == entry.id && StringView(fieldName.Data(), fieldName.Size()) == name) {
                return entry.id;
            }
        }
    }

    return Guid{};
}

} // namespace rocks::graph_detail

namespace rocks {
namespace {

using namespace graph_detail;

// 그래프 저장 노드의 필드 루프 쪽 일이다: 필드 writer를 문맥에 걸고, 필드를 Record에 더한 뒤 그
// 필드의 외부 참조 위치·weak 지연 항목을 필드 writer offset에서 Record offset으로 바꾼다.
class NodeFieldSink final : public ObjectFieldSink {
public:
    NodeFieldSink(Array<SaveNode>& nodes, usize nodeIndex, GraphEncodeContext& context) noexcept
        : nodes_(nodes), nodeIndex_(nodeIndex), context_(context) {
    }

    const TypeLease& Lease() noexcept override {
        return nodes_[nodeIndex_].lease;
    }

    // 이 필드의 외부 참조 위치는 [fieldPosition_, 끝), weak 지연 항목은 [fieldWeak_, 끝)이고 필드
    // writer 안 offset으로 기록된다.
    void BeginField(ArchiveWriter& writer) noexcept override {
        fieldPosition_ = context_.PositionCount();
        fieldWeak_ = context_.WeakDeferralCount();
        context_.SetFieldWriter(&writer);
    }

    void EndField() noexcept override {
        context_.SetFieldWriter(nullptr);
    }

    Result<void> FieldAdded(usize payloadOffset) noexcept override {
        if (auto rebased =
                context_.RebasePositions(fieldPosition_, context_.PositionCount(), payloadOffset);
            !rebased) {
            return rebased;
        }

        return context_.RebaseWeakDeferrals(fieldWeak_, payloadOffset);
    }

private:
    Array<SaveNode>& nodes_;
    usize nodeIndex_;
    GraphEncodeContext& context_;
    usize fieldPosition_ = 0;
    usize fieldWeak_ = 0;
};

// 노드의 차이 쓰기 기준을 고른다(Docs/Design/Prefab 10.6절 — 노드별 기준): 생성 출처가
// ClassSubobject이고 Outer가 집합 안 소유 노드(종류 1로 쓰일 노드)면 소유 클래스 표에서 이름 = 소유
// 필드 도구 이름인 항목의 SubobjectGuid로 AcquireNodeBaseline을 부르고, 그 밖은 구체 클래스
// 기준이다. 표에 맞는 이름이 없으면 클래스 기준이다(선언 subobject 가리기가 뒤에서 거부한다).
Result<NodeBaseline> NodeBaselineRecord(Allocator& allocator, ObjectRegistry& registry,
                                        const ObjectAccessContext& access, Array<SaveNode>& nodes,
                                        usize nodeIndex, GraphEncodeContext& context,
                                        ClassDefaultsConfiguration configuration) noexcept {
    using Out = Result<NodeBaseline>;
    const ObjectHandle handle = nodes[nodeIndex].handle;
    const uint32 owner =
        nodes[nodeIndex].outer != ObjectHandle{} ? context.LocalOf(nodes[nodeIndex].outer) : 0;
    if (owner != 0 && nodes[owner - 1].lease.Schema().subobjects.Size() != 0) {
        auto origin = registry.GetOrigin(access, handle);
        if (!origin) {
            return Out::Failure(origin.Error());
        }

        if (origin.Value() == ObjectOrigin::ClassSubobject) {
            // 이름은 이름 버퍼(이미 모았다)에서 읽고, 이름을 모으지 않는 저장이면 Registry에서
            // 읽는다(선언 subobject는 그때 가리기가 거부하지만 기준은 먼저 정한다).
            String fetched(allocator);
            StringView name(context.Names().Data() + nodes[nodeIndex].nameOffset,
                            nodes[nodeIndex].nameBytes);
            if (nodes[nodeIndex].nameBytes == 0) {
                if (auto named = registry.GetName(access, handle, fetched); !named) {
                    return Out::Failure(named.Error());
                }

                name = fetched.View();
            }

            const TypeLease& ownerLease = nodes[owner - 1].lease;
            if (const Guid entry = FindSubobjectEntry(ownerLease.Schema(), name); entry != Guid{}) {
                return AcquireNodeBaseline(nodes[nodeIndex].lease, &ownerLease, entry,
                                           configuration, allocator);
            }
        }
    }

    return AcquireNodeBaseline(nodes[nodeIndex].lease, nullptr, Guid{}, configuration, allocator);
}

// 노드 하나의 필드를 encode해 Record를 만든다. fileBytes는 지금까지의 출력 byte 누계이고 이 노드의
// Bytes(Record)와(NodeTable이면) 노드 항목, 외부 참조 위치 표 메모리를 더해 maxBytes와 비교한다.
// 필드마다 외부 참조 위치를 필드 writer offset에서 Record offset으로 바꾼다.
Result<void> SaveNodeFields(Allocator& allocator, ObjectRegistry& registry,
                            const ObjectAccessContext& access, Array<SaveNode>& nodes,
                            usize nodeIndex, Budget& budget, usize& fileBytes, bool nodeTable,
                            GraphBaseline baseline, const GraphOverrides* overrides,
                            GraphEncodeContext& context) noexcept {
    const ObjectHandle handle = nodes[nodeIndex].handle;
    // 이 노드의 필드를 encode하는 동안 owner를 고정한다(필드마다 잠그지 않는다). 저장 중 콜백이
    // Registry를 바꾸지 않는다는 계약을 어겨도, encode가 순회하는 owner 밖 버퍼(String·Soft 경로·
    // 컨테이너 원소)를 컨테이너·참조 변경 API와 등록된 필드 쓰기가 해제하지 못하고 Busy가 된다.
    // 실패·성공 모든 경로에서 범위를 벗어날 때 풀린다.
    auto pin = registry.PinForEncode(access, handle);
    if (!pin) {
        return Result<void>::Failure(pin.Error());
    }

    // 집합 노드는 encode 전에 배치를 검사했다. Include가 더한 노드는 여기서 검사한다(같은 판정을 두
    // 번 해도 결과는 같다).
    auto layout = ValidateLayout(nodes[nodeIndex].lease, budget);
    if (!layout) {
        return layout;
    }

    const auto& schema = nodes[nodeIndex].lease.Schema();
    // builder의 필드 수 한도는 이 객체 필드를 세기 전의 남은 누계다(로드와 같은 기준). 크기 한도는
    // 남은 파일 byte(이 노드의 Record 길이 prefix와 NodeTable 항목, 지금까지의 위치 표를 뺀 것)라
    // 넘칠 Record를 끝까지 만들지 않고, 노드 Record들의 합이 maxBytes로 묶인다(필드 writer도 같은
    // 한도로 연다).
    // 선언 subobject 노드(종류 1)는 이름을 비워 쓰지만 가리기가 encode 뒤라 이름 byte를 그대로
    // 청구한다(조금 넉넉하다 — maxBytes 경계에서만 차이).
    const usize entryBytes = nodeTable ? NodeEntryBytes + nodes[nodeIndex].nameBytes : 0;
    const usize firstPosition = context.PositionCount();
    usize reserved = 0;
    if (!TryAdd(fileBytes, RecordPrefixBytes, reserved) ||
        !TryAdd(reserved, entryBytes, reserved) ||
        !TryAdd(reserved, context.TableBytes(), reserved)) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    RecordLimits recordLimits = budget.Record();
    recordLimits.archive.maxTotalBytes =
        reserved < budget.limits.maxBytes ? budget.limits.maxBytes - reserved : 0;
    auto counted = budget.AddFields(schema.fields.Size());
    if (!counted) {
        return counted;
    }

    context.BeginObject(schema.id, static_cast<uint32>(nodeIndex), fileBytes);
    // 차이 쓰기(A5b): 그 구체 클래스의 기준 레코드를 연다. 레코드가 없는 타입은 전부 쓴다.
    if (baseline != GraphBaseline::None) {
        const ClassDefaultsConfiguration configuration = baseline == GraphBaseline::Editor
                                                             ? ClassDefaultsConfiguration::Editor
                                                             : ClassDefaultsConfiguration::Cooked;
        auto record = NodeBaselineRecord(allocator, registry, access, nodes, nodeIndex, context,
                                         configuration);
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        if (record.Value().present) {
            if (auto opened =
                    context.BeginBaseline(schema, record.Value().record,
                                          overrides != nullptr ? overrides->Find(handle) : nullptr);
                !opened) {
                return opened;
            }
        }

        // 선언 subobject의 소유 구조 필드는 기준과 같아도 쓴다: 소유 객체의 Root 필드, 선언
        // subobject의 부착 부모(Docs/Design/Prefab 10.4절).
        const Guid root = schema.subobjects.Size() != 0 ? schema.subobjectRootField : Guid{};
        Guid attach{};
        if (schema.subobjectAttachField != Guid{}) {
            auto origin = registry.GetOrigin(access, handle);
            if (!origin) {
                return Result<void>::Failure(origin.Error());
            }

            attach = origin.Value() == ObjectOrigin::ClassSubobject ? schema.subobjectAttachField
                                                                    : Guid{};
        }

        context.SetForcedFields(root, attach);
    }

    Span<const bool> visit{};
    if (context.ReferencesOnly()) {
        auto mask = context.ReferenceFieldMask(nodes[nodeIndex].lease);
        if (!mask) {
            return Result<void>::Failure(mask.Error());
        }

        visit = mask.Value();
    }

    RecordBuilder record(allocator, schema.id, schema.version, recordLimits);
    usize payloadBytes = 0;
    NodeFieldSink sink(nodes, nodeIndex, context);
    auto encoded = EncodeObjectFields(allocator, &registry, access, handle, budget,
                                      recordLimits.archive.maxTotalBytes, context, record, sink,
                                      payloadBytes, visit);
    context.EndBaseline();
    if (!encoded) {
        return encoded;
    }

    // 이 노드가 출력에 더하는 byte: Bytes(Record) = 8 + 44 + payload, NodeTable이면 노드 항목.
    // 외부 참조 위치 표와 weak 지연 항목 메모리도 그래프 바이트 누계에 든다(5.3절, 리플렉션 B9
    // 5.1절).
    usize recordBytes = 0;
    usize total = 0;
    usize charged = 0;
    if (!TryAdd(payloadBytes, RecordHeaderBytes, recordBytes) ||
        !TryAdd(fileBytes, RecordPrefixBytes, total) || !TryAdd(total, recordBytes, total) ||
        !TryAdd(total, entryBytes, total) || !TryAdd(total, context.TableBytes(), charged)) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    if (charged > budget.limits.maxBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto spent = budget.Spend(static_cast<uint64>(recordBytes) + 1);
    if (!spent) {
        return spent;
    }

    auto output = record.Build();
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    // encode가 nodes를 재할당했을 수 있으므로 이전 원소 참조를 저장하지 않고 index로 다시 접근한다.
    nodes[nodeIndex].type = schema.id;
    nodes[nodeIndex].record = Move(output.Value());
    nodes[nodeIndex].firstPosition = firstPosition;
    fileBytes = total;
    return Result<void>::Success();
}

} // namespace

Result<NodeBaseline> AcquireNodeBaseline(const TypeLease& node, const TypeLease* owner,
                                         Guid subobject, ClassDefaultsConfiguration configuration,
                                         Allocator& scratch) noexcept {
    using Out = Result<NodeBaseline>;
    if (owner != nullptr) {
        if (subobject == Guid{}) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        const TypeSchema& ownerSchema = owner->Schema();
        for (usize index = 0; index < ownerSchema.subobjects.Size(); ++index) {
            if (ownerSchema.subobjects[index].id != subobject) {
                continue;
            }

            ClassDefaultsDiagnostic why;
            auto entries = AcquireSubobjectDefaults(*owner, scratch, &why);
            if (!entries) {
                if (IsClassWithoutDefaults(why.reason)) {
                    return Out::Success({});
                }

                return Out::Failure(entries.Error());
            }

            return Out::Success({true, entries.Value()[index].Record(configuration)});
        }

        return Out::Failure(ErrorCode::InvalidArgument);
    }

    ClassDefaultsDiagnostic why;
    auto defaults = AcquireClassDefaults(node, scratch, &why);
    if (defaults) {
        return Out::Success({true, defaults.Value()->Record(configuration)});
    }

    // 레코드 없는 타입(불완전 레이아웃·손 함수표·객체 밖 필드 초기값 없음)은 전부 저장한다.
    if (!IsClassWithoutDefaults(why.reason)) {
        return Out::Failure(defaults.Error());
    }

    return Out::Success({});
}

Result<ObjectGraphSaveResult> SaveObjectGraphSet(Allocator& allocator, ObjectRegistry& registry,
                                                 const ObjectAccessContext& access,
                                                 Span<const ObjectHandle> set,
                                                 ObjectGraphSaveOptions options) noexcept {
    using Output = Result<ObjectGraphSaveResult>;
    if (options.declaredSubobjects != nullptr) {
        options.declaredSubobjects->Clear();
    }

    if (options.limits.maxObjects > MaxNodeCount ||
        options.limits.maxExternalReferences > MaxExternalCount) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    if (set.Size() == 0) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    // 참조만 저장(LP3f)은 byte 출력 형식(차이 쓰기·노드 표)과 함께 쓰지 않는다.
    if (options.referencesOnly &&
        (options.baseline != GraphBaseline::None || options.writeNodeTable ||
         options.declaredSubobjects != nullptr)) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    // weak 외부 import는 Include의 weak 지연 덮어쓰기와 겹치고 참조만 보는 검사에는 뜻이 없다.
    if (options.weakExternals == GraphWeakExternalPolicy::Import &&
        (options.externals == GraphExternalPolicy::Include || options.referencesOnly)) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    // 차이 쓰기 기준 구성은 저장 정책과 맞아야 한다(A5b — Editor는 EditorOnly를 쓰고 Cooked는 뺀다,
    // 포함 필터 저장은 차이 형식이 아니다).
    if (options.baseline != GraphBaseline::None) {
        const bool editorOnlyExcluded =
            (options.policy.excludedFlags & static_cast<uint32>(FieldFlags::EditorOnly)) != 0;
        if (options.policy.includeFlags != 0 ||
            editorOnlyExcluded != (options.baseline == GraphBaseline::Cooked)) {
            return Output::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (ObjectHandle handle : set) {
        if (handle.IsNull()) {
            return Output::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (options.limits.maxObjects == 0 || set.Size() > options.limits.maxObjects ||
        options.limits.maxBytes < HeaderBytes) {
        return Output::Failure(ErrorCode::CapacityExceeded);
    }

    auto budget = Budget::Create(allocator, options.limits);
    if (!budget) {
        return Output::Failure(budget.Error());
    }

    Array<SaveNode> nodes(allocator);
    GraphEncodeContext context(allocator, registry, access, nodes, budget.Value(), options);
    if (auto added = context.AddSetNodes(set); !added) {
        return Output::Failure(added.Error());
    }

    // 첫 노드의 Borrow가 저장 끝까지 GC slice를 막는다.
    auto hold = registry.Resolve<Object>(access, set[0]);
    if (!hold) {
        return Output::Failure(hold.Error());
    }

    if (auto opened = context.OpenSetNodes(); !opened) {
        return Output::Failure(opened.Error());
    }

    for (usize index = 0; index < nodes.Size(); ++index) {
        if (auto layout = ValidateLayout(nodes[index].lease, budget.Value()); !layout) {
            return Output::Failure(layout.Error());
        }

        // 패키지 저장(Exclude)의 집합은 저장 불가 객체(클래스·Runtime 출처)를 담지 않는다(호출자가
        // 미리 거른다 — root 포함, 리플렉션 B9h2, Docs/Design/Prefab 14.4절).
        if (options.unsaveable == UnsaveablePolicy::Exclude) {
            auto unsaveable = IsUnsaveableObject(registry, access, nodes[index].handle,
                                                 nodes[index].lease, options.unsaveableTypeFlags);
            if (!unsaveable) {
                return Output::Failure(unsaveable.Error());
            }

            if (unsaveable.Value()) {
                return Output::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    if (auto prepared = context.PrepareInclude(); !prepared) {
        return Output::Failure(prepared.Error());
    }

    // Include는 encode 중에 노드를 끝에 더하므로 매번 크기를 다시 본다(더한 노드도 이 순서로 encode
    // 된다 — 외부 참조 위치 표가 노드 순서다).
    usize bytes = HeaderBytes;
    for (usize index = 0; index < nodes.Size(); ++index) {
        auto saved =
            SaveNodeFields(allocator, registry, access, nodes, index, budget.Value(), bytes,
                           options.writeNodeTable, options.baseline, options.overrides, context);
        if (!saved) {
            return Output::Failure(saved.Error());
        }
    }

    // Include의 weak 지연 항목을 최종 집합으로 덮어쓰고 집합 밖 항목을 기록 순서대로 진단한다
    // (노드 encode 순서와 무관한 결과 — 리플렉션 B9 5.1절).
    if (auto resolved = context.ResolveWeakDeferrals(); !resolved) {
        return Output::Failure(resolved.Error());
    }

    // 선언 subobject 가리기는 NodeTable의 노드 종류와 declaredSubobjects 배열의 값만 정한다. 참조만
    // 저장(LP3f)은 출력이 없고 이름 버퍼도 모으지 않으므로 가리지 않는다(레벨 저장 검증이 선언
    // subobject를 가진 Actor를 거부하지 않는다 — LevelPackage 02장 2.6절). 한도 청구는 가리기와
    // 같은 양(노드 수)이다.
    if (options.referencesOnly) {
        if (auto spent = budget.Value().Spend(nodes.Size()); !spent) {
            return Output::Failure(spent.Error());
        }
    } else if (auto classified = ClassifyDeclaredSubobjects(
                   nodes, context, registry, access,
                   options.writeNodeTable || options.declaredSubobjects != nullptr, budget.Value());
               !classified) {
        return Output::Failure(classified.Error());
    }

    Array<uint32> outers(allocator);
    bool baseOuter = false;
    if (options.writeNodeTable) {
        auto resolved = ResolveNodeTable(nodes, context, outers, budget.Value());
        if (!resolved) {
            return Output::Failure(resolved.Error());
        }

        baseOuter = resolved.Value();
    }

    // 참조만 저장(LP3f)은 출력 byte와 위치 표를 만들지 않는다.
    auto output = options.referencesOnly
                      ? Result<Array<uint8>>::Success(Array<uint8>(allocator))
                      : WriteGraph(allocator, nodes, context, outers, baseOuter, budget.Value());
    if (!output) {
        return Output::Failure(output.Error());
    }

    if (options.referencesOnly) {
        context.Positions().Clear();
    }

    // 마지막 output 할당 callback까지 포함하여 모든 노드와 외부 참조 대상의 논리 수명을 다시
    // 확인한 뒤 게시한다(결과의 handle이 게시 시점에 모두 생존 객체다). weak 전용 import는 죽은
    // 대상을 그대로 쓰는 것이 계약이므로 보지 않는다(GraphWeakExternalPolicy::Import).
    auto alive = [&](ObjectHandle handle) noexcept -> Result<void> {
        auto lifecycle = registry.InspectLifecycle(access, handle);
        if (!lifecycle) {
            return Result<void>::Failure(lifecycle.Error());
        }

        if (lifecycle.Value() != ObjectLifecycle::Alive) {
            return Result<void>::Failure(ErrorCode::Destroyed);
        }

        return Result<void>::Success();
    };

    Array<ObjectHandle> handles(allocator);
    if (auto reserved = handles.TryReserve(nodes.Size()); !reserved) {
        return Output::Failure(reserved.Error());
    }

    for (usize index = 0; index < nodes.Size(); ++index) {
        if (auto live = alive(nodes[index].handle); !live) {
            return Output::Failure(live.Error());
        }

        if (!handles.TryPushBack(nodes[index].handle)) {
            return Output::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const GraphExternal& external : context.Externals()) {
        if (external.weakOnly) {
            continue;
        }

        if (auto live = alive(external.target); !live) {
            return Output::Failure(live.Error());
        }
    }

    // 실패할 수 있는 일이 모두 끝난 뒤에 채운다(실패하면 배열이 비어 있다는 계약).
    if (options.declaredSubobjects != nullptr) {
        if (auto reserved = options.declaredSubobjects->TryReserve(nodes.Size()); !reserved) {
            return Output::Failure(reserved.Error());
        }

        for (const SaveNode& node : nodes) {
            if (!options.declaredSubobjects->TryPushBack(node.subobjectId)) {
                platform::Fatal("Object graph declared subobject reservation failed");
            }
        }
    }

    return Output::Success(
        SaveResultAccess::Make(Move(output.Value()), Move(handles), Move(context.Externals()),
                               Move(context.Positions()), options.limits.maxExternalReferences));
}

Result<Array<uint8>> SaveObjectGraph(Allocator& allocator, ObjectRegistry& registry,
                                     const ObjectAccessContext& access, ObjectHandle root,
                                     ObjectGraphSaveOptions options) noexcept {
    options.externals = GraphExternalPolicy::Include;
    options.writeNodeTable = true;
    const ObjectHandle set[] = {root};
    auto saved = SaveObjectGraphSet(allocator, registry, access, set, Move(options));
    if (!saved) {
        return Result<Array<uint8>>::Failure(saved.Error());
    }

    return Result<Array<uint8>>::Success(saved.Value().TakeBytes());
}

} // namespace rocks
