#include "RevertValue.h"

#include "PartialDecodeContext.h"

namespace rocks::graph_detail {
namespace {

// 되돌리기 값의 해석 문맥이다. 객체 하나를 읽는 문맥과 세 가지가 다르다: 컨테이너마다 MaxElements를
// 지키고(그래프 읽기는 보지 않는다 — 넘긴 값은 저장이 거부한다), 담긴 형식이 없어서 실패했는지를
// 기억하며, struct 검증 hook을 끈다.
class RevertValueContext final : public PartialDecodeContext {
public:
    RevertValueContext(Allocator& allocator, const PartialDecodeSource& source, Budget& budget,
                       const PartialRecordOptions& options,
                       const PartialRecordReferences& references, PartialRecords& records,
                       TypeId type, bool validate) noexcept
        : PartialDecodeContext(allocator, source, budget, options, references, records, type,
                               nullptr, validate) {
        SetValidatesStructs(false);
    }

    // codec은 컨테이너마다 그 필드 위치에서 원소 수로 한 번 부른다(바이트 배열은 아래 함수).
    Result<void> AddElements(usize count) noexcept override {
        if (auto checked = CheckByteArray(count); !checked) {
            return checked;
        }

        return PartialDecodeContext::AddElements(count);
    }

    // 지금 필드의 상한이다. 넘는 값을 되돌리면 그 객체를 저장할 수 없다.
    Result<void> CheckByteArray(usize count) noexcept override {
        return count > Field().maxElements ? Result<void>::Failure(ErrorCode::CapacityExceeded)
                                           : Result<void>::Success();
    }

    Result<TypeLease> AcquireInstancedStructType(TypeId type) noexcept override {
        auto acquired = PartialDecodeContext::AcquireInstancedStructType(type);
        if (!acquired && acquired.Error() == ErrorCode::NotFound) {
            missingType_ = true;
        }

        return acquired;
    }

    Result<TypeLease> AcquirePropertyBagLayout(Span<const PropertyBagPropertyDesc> descs,
                                               PropertyBagError* reason) noexcept override {
        PropertyBagError found = PropertyBagError::None;
        auto acquired = PartialDecodeContext::AcquirePropertyBagLayout(descs, &found);
        if (reason != nullptr) {
            *reason = found;
        }

        if (!acquired) {
            const ErrorCode error = acquired.Error();
            // 서술의 형식이 없거나, 이 스레드가 새 배치를 만들 수 없다.
            missingType_ =
                missingType_ ||
                (error == ErrorCode::NotFound && found == PropertyBagError::TypeNotFound) ||
                (error == ErrorCode::WrongThread && found == PropertyBagError::LayoutNotRegistered);
        }

        return acquired;
    }

    // 담긴 struct나 묶음 배치의 형식을 얻지 못했는지다. 등록되지 않은 ClassRef도 NotFound라 오류
    // 코드만으로는 가를 수 없다.
    bool MissedType() const noexcept {
        return missingType_;
    }

private:
    bool missingType_ = false;
};

// 계획의 참조 번호를 푸는 사용자 자료다.
struct PlanReferences {
    const RevertValueSource* source = nullptr;
};

// 적용이 계획의 참조를 방문 순서대로 내주는 사용자 자료다.
struct RecordedReferences {
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    Span<const RevertReference> references;
    usize next = 0;
};

// weak 대상이 아직 살아 있으면 그 handle, 죽었거나 파괴가 요청됐으면 null이다.
Result<ObjectHandle> LiveWeakTarget(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle target) noexcept {
    if (target.IsNull()) {
        return Result<ObjectHandle>::Success(target);
    }

    auto lifecycle = registry.InspectLifecycle(access, target);
    if (!lifecycle) {
        const ErrorCode error = lifecycle.Error();
        if (error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed) {
            return Result<ObjectHandle>::Success(ObjectHandle{});
        }

        return Result<ObjectHandle>::Failure(error);
    }

    return Result<ObjectHandle>::Success(
        lifecycle.Value() == ObjectLifecycle::Alive ? target : ObjectHandle{});
}

Result<ObjectHandle> ResolvePlanned(uint32 wire, bool weak, void* user) noexcept {
    const RevertValueSource& source = *static_cast<const PlanReferences*>(user)->source;
    if (source.resolve == nullptr || source.registry == nullptr || source.access == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto target = source.resolve(source.user, wire);
    if (!target || !weak) {
        return target;
    }

    return LiveWeakTarget(*source.registry, *source.access, target.Value());
}

Result<ObjectHandle> ResolveRecorded(uint32 wire, bool weak, void* user) noexcept {
    auto& recorded = *static_cast<RecordedReferences*>(user);
    if (recorded.next >= recorded.references.Size()) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    const RevertReference& reference = recorded.references[recorded.next++];
    if (reference.wire != wire || reference.weak != weak) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    return weak ? LiveWeakTarget(*recorded.registry, *recorded.access, reference.target)
                : Result<ObjectHandle>::Success(reference.target);
}

// 되돌리는 필드의 함수표다. 최상위 필드면 top, struct 멤버면 member다.
struct RevertLeaf {
    const RuntimeFieldOps* top = nullptr;
    const RuntimeStructFieldOps* member = nullptr;
};

// steps의 남은 단계마다 위치를 열고 끝에서 body(leaf)를 부른다(struct와 Optional<struct>의 멤버로
// 내려간다).
template <class Body>
Result<void> AtMember(FieldDecodeContext& context, StructView view, Span<const PathStep> steps,
                      Body& body) noexcept {
    if (view.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const usize index = view.FieldIndex(steps[0].fieldId);
    if (index == StructView::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const TypeSchema& schema = view.Schema();
    const StructView structure = view.FieldStruct(index);
    FieldScope scope(context, schema.fields[index], schema.id, view.FieldEnum(index), structure,
                     FieldCodecFrame::NoIndex, view.FieldKeyEnum(index));
    if (steps.Size() > 1) {
        return AtMember(context, structure, steps.Slice(1, steps.Size() - 1), body);
    }

    return body(RevertLeaf{nullptr, &view.FieldOps(index)});
}

// type의 steps 위치를 열고 끝에서 body를 부른다. 깊이와 유효 플래그가 객체 전체를 읽을 때와 같다.
template <class Body>
Result<void> AtRevertPosition(FieldDecodeContext& context, const TypeLease& type,
                              Span<const PathStep> steps, Body&& body) noexcept {
    if (steps.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize index = type.FieldIndex(steps[0].fieldId);
    if (index == TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const TypeSchema& schema = type.Schema();
    const StructView structure = type.FieldStruct(index);
    FieldScope scope(context, schema.fields[index], schema.id, type.FieldEnum(index), structure,
                     FieldCodecFrame::NoIndex, type.FieldKeyEnum(index));
    if (steps.Size() > 1) {
        return AtMember(context, structure, steps.Slice(1, steps.Size() - 1), body);
    }

    return body(RevertLeaf{type.FieldOps(index), nullptr});
}

// 지금 위치의 값을 상자에 담을 수 있는지다. 원소·값이 강한 참조이거나, 담은 struct가 강한 참조·
// Registry 컨테이너·복사할 수 없는 멤버를 담으면 거짓이다.
bool FitsDetachedValue(const FieldCodecFrame& frame) noexcept {
    const FieldSchema& field = *frame.field;
    if (field.element.kind == ValueKind::ObjectReference) {
        return false;
    }

    if (field.element.kind != ValueKind::Struct) {
        return true;
    }

    const StructView view = frame.structure;
    return !view.IsEmpty() && !view.ContainsStrongReference() && !view.ContainsReferenceArray() &&
           view.StructOps().copy != nullptr && view.StructOps().swap != nullptr;
}

// 읽기 1단계다: 값 없이 payload 전체를 검증하고 기록한다. 상자가 아니라 타입 함수표의 codec을
// 쓴다(상자에 담을 수 없는 값도 같은 길로 검증한다). 담을 형식이 없으면 Unsupported다.
Result<void> ValidateRevertValue(RevertValueContext& context, const TypeLease& type,
                                 const RevertOperation& operation) noexcept {
    const Span<const PathStep> steps(operation.steps, operation.stepCount);
    auto validated = AtRevertPosition(
        context, type, steps, [&](const RevertLeaf& leaf) noexcept -> Result<void> {
            if (!FitsDetachedValue(*context.Current())) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            const FieldView field{context.Field().id, operation.wire, operation.payload.View()};
            if (leaf.member != nullptr && leaf.member->decode != nullptr) {
                return leaf.member->decode(*leaf.member, nullptr, ObjectHandle{}, nullptr, field,
                                           context);
            }

            if (leaf.top != nullptr && leaf.top->decode != nullptr) {
                return leaf.top->decode(*leaf.top, nullptr, ObjectHandle{}, field, context);
            }

            return Result<void>::Failure(ErrorCode::Unsupported);
        });
    if (!validated && context.MissedType()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return validated;
}

// payload는 이미 메모리에 있고 필드·원소마다 byte가 있으므로 읽는 양은 payload 크기가 막는다.
PartialRecordOptions RevertValueOptions() noexcept {
    PartialRecordOptions options;
    options.limits = UnlimitedGraphLimits();
    return options;
}

// codec이 지금 값 위에 덧쓰는 종류다(배열·Map·Set은 codec이 비우고 채운다).
bool StartsFromDefault(ValueKind kind) noexcept {
    return kind == ValueKind::StaticArray || kind == ValueKind::InstancedStruct ||
           kind == ValueKind::PropertyBag;
}

} // namespace

Result<void> PlanRevertValue(Allocator& scratch, const RevertValueSource& source,
                             const TypeLease& type, RevertOperation& operation) noexcept {
    const PartialRecordOptions options = RevertValueOptions();
    auto budget = Budget::Create(scratch, options.limits);
    if (!budget) {
        return Result<void>::Failure(budget.Error());
    }

    PlanReferences planned{&source};
    PartialRecordReferences references;
    references.resolve = &ResolvePlanned;
    references.user = &planned;
    const PartialDecodeSource decode{source.types, source.names, nullptr, source.registry,
                                     source.access};
    PartialRecords records(scratch);
    RevertValueContext context(scratch, decode, budget.Value(), options, references, records,
                               type.Id(), true);
    if (auto validated = ValidateRevertValue(context, type, operation); !validated) {
        return validated;
    }

    // 이름을 미리 넣어 둔다 — 풀이 없거나 넣지 못하면 쓰기 전에 드러난다.
    if (auto interned = context.InternNames(); !interned) {
        return interned;
    }

    operation.references.Clear();
    for (const ResolvedReference& reference : records.references) {
        if (auto kept = operation.references.TryPushBack(
                RevertReference{reference.wire, reference.weak, reference.handle});
            !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void> ApplyRevertValue(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const TypeLease& type, const RevertOperation& operation,
                              DetachedValue& box) noexcept {
    const FieldSchema* boxed = box.Field();
    if (boxed == nullptr || operation.stepCount == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (StartsFromDefault(boxed->value.kind)) {
        if (auto reset = box.ResetToDefault(); !reset) {
            return reset;
        }
    }

    Allocator& scratch = operation.payload.GetAllocator();
    const PartialRecordOptions options = RevertValueOptions();
    auto budget = Budget::Create(scratch, options.limits);
    if (!budget) {
        return Result<void>::Failure(budget.Error());
    }

    RecordedReferences recorded{&registry, &access, operation.references.View(), 0};
    PartialRecordReferences references;
    references.resolve = &ResolveRecorded;
    references.user = &recorded;
    const PartialDecodeSource source{registry.Types(), registry.Names(), nullptr, &registry,
                                     &access};
    PartialRecords records(scratch);
    {
        RevertValueContext validate(scratch, source, budget.Value(), options, references, records,
                                    type.Id(), true);
        if (auto validated = ValidateRevertValue(validate, type, operation); !validated) {
            return validated;
        }
    }

    RevertValueContext context(scratch, source, budget.Value(), options, references, records,
                               type.Id(), false);
    if (auto interned = context.InternNames(); !interned) {
        return interned;
    }

    // 객체를 만들지 않는 트랜잭션이다. 게시나 통지 때 열려 있지 않게 여기서 닫는다.
    ConstructionContext construction(registry, access);
    if (auto open = construction.CheckOpen(); !open) {
        return open;
    }

    const Span<const PathStep> steps(operation.steps, operation.stepCount);
    auto decoded =
        AtRevertPosition(context, type, steps, [&](const RevertLeaf&) noexcept -> Result<void> {
            const FieldView field{context.Field().id, operation.wire, operation.payload.View()};
            return DecodeDetached(construction, box, field, context);
        });
    if (!decoded) {
        return decoded;
    }

    return context.Finish();
}

} // namespace rocks::graph_detail
