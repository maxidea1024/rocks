#include "EditUndoReferences.h"
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PropertyPathInternal.h"

#include <Base/PlacementNew.h>
#include <Core/Algorithms.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

// undo 참조 기록이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 ST4c3a): 강한 참조
// 최상위 필드(ObjectRef·ObjectRefArray·ObjectRefMap)의 handle 내용을 기록하고, ApplyUndo가 대입
// 묶음(리플렉션 B9i3c)의 참조 게시 경로로 값 자리와 한 묶음에서 맞바꾼다.
namespace rocks {

namespace detail {

struct UndoReferenceAccess {
    static UndoReferenceShape& Shape(UndoReferenceValue& value) noexcept {
        return value.shape_;
    }

    static Guid& Field(UndoReferenceValue& value) noexcept {
        return value.field_;
    }

    static TypeLease& Lease(UndoReferenceValue& value) noexcept {
        return value.lease_;
    }

    static ObjectHandle& Single(UndoReferenceValue& value) noexcept {
        return value.single_;
    }

    static Array<ObjectHandle>& Elements(UndoReferenceValue& value) noexcept {
        return value.elements_;
    }

    static void*& Clone(UndoReferenceValue& value) noexcept {
        return value.clone_;
    }

    static const ReferenceStageOps*& Ops(UndoReferenceValue& value) noexcept {
        return value.ops_;
    }

    static Allocator*& ContainerAllocator(UndoReferenceValue& value) noexcept {
        return value.containerAllocator_;
    }
};

} // namespace detail

namespace {

using detail::UndoReferenceAccess;

// 필드 스키마의 강한 참조 모양이다(받지 않는 모양은 None).
UndoReferenceShape ShapeOf(const FieldSchema& field) noexcept {
    switch (field.value.kind) {
    case ValueKind::ObjectReference:
        return UndoReferenceShape::Single;
    case ValueKind::Array:
        return field.element.kind == ValueKind::ObjectReference ? UndoReferenceShape::Array
                                                                : UndoReferenceShape::None;
    case ValueKind::Map:
        return field.element.kind == ValueKind::ObjectReference ? UndoReferenceShape::Map
                                                                : UndoReferenceShape::None;
    default:
        return UndoReferenceShape::None;
    }
}

// 최상위 필드 하나의 경로를 묶는다(step의 수명 동안 유효하다).
PropertyPath FieldPath(const PathStep& step) noexcept {
    return PropertyPath{Span<const PathStep>(&step, 1), {}};
}

} // namespace

void UndoReferenceValue::Reset() noexcept {
    if (clone_ != nullptr) {
        ops_->destroyClone(clone_);
        clone_ = nullptr;
    }

    ops_ = nullptr;
    containerAllocator_ = nullptr;
    elements_.Clear();
    single_ = {};
    lease_ = TypeLease{};
    field_ = {};
    shape_ = UndoReferenceShape::None;
}

Result<void> UndoReferenceValue::AppendHandles(Array<ObjectHandle>& out) const noexcept {
    if (shape_ == UndoReferenceShape::Map) {
        return clone_ != nullptr ? ops_->collect(clone_, out) : Result<void>::Success();
    }

    return out.TryAppend(Handles());
}

usize UndoReferenceValue::ReplaceTargets(ObjectHandle (*replace)(void* user,
                                                                 ObjectHandle handle) noexcept,
                                         void* user) noexcept {
    const auto one = [replace, user](ObjectHandle& handle) noexcept -> usize {
        if (handle.IsNull()) {
            return 0;
        }

        const ObjectHandle next = replace(user, handle);
        if (next == handle) {
            return 0;
        }

        handle = next;
        return 1;
    };
    switch (shape_) {
    case UndoReferenceShape::Single:
        return one(single_);
    case UndoReferenceShape::Array: {
        usize count = 0;
        for (ObjectHandle& element : elements_) {
            count += one(element);
        }

        return count;
    }
    case UndoReferenceShape::Map:
        return clone_ != nullptr ? ops_->replaceMatching(clone_, replace, user) : 0;
    case UndoReferenceShape::None:
        break;
    }

    return 0;
}

namespace {

// 정렬된 대상 집합에 handle이 있는지다(필드 세기의 match).
bool InSortedTargets(void* user, ObjectHandle handle) noexcept {
    const auto& targets = *static_cast<const Span<const ObjectHandle>*>(user);
    return algo::BinarySearch(targets, handle, &ObjectHandleLess) != algo::NotFound;
}

} // namespace

Result<void> CollectStrongReferrers(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    Span<const ObjectHandle> targets,
                                    Array<StrongReferenceField>& out) noexcept {
    Array<StrongReferrer> referrers(registry.ObjectAllocator());
    if (auto found = registry.FindStrongReferrers(access, targets, referrers); !found) {
        return found;
    }

    if (referrers.IsEmpty()) {
        return Result<void>::Success();
    }

    // 대상 집합의 정렬 사본이다(필드의 handle마다 이진 검색 — 중복은 검색에 영향이 없다).
    Array<ObjectHandle> sorted(registry.ObjectAllocator());
    if (auto appended = sorted.TryAppend(targets); !appended) {
        return appended;
    }

    algo::Sort(sorted.View(), &ObjectHandleLess);
    Span<const ObjectHandle> sortedView = sorted.View();
    const usize before = out.Size();
    auto fail = [&out, before](ErrorCode error) noexcept {
        (void)out.TryResize(before);
        return Result<void>::Failure(error);
    };
    Array<ObjectHandle> handles(registry.ObjectAllocator());
    for (const StrongReferrer& referrer : referrers) {
        auto lease = registry.AcquireType(access, referrer.owner);
        if (!lease) {
            return fail(lease.Error());
        }

        uint64 accounted = 0;
        const Span<const FieldSchema> fields = lease.Value().Schema().fields;
        for (const FieldSchema& schema : fields) {
            const UndoReferenceShape shape = ShapeOf(schema);
            if (shape == UndoReferenceShape::None) {
                continue;
            }

            UndoReferenceValue record(registry.ObjectAllocator());
            if (auto captured =
                    CaptureUndoReferences(registry, access, referrer.owner, schema.id, record);
                !captured) {
                return fail(captured.Error());
            }

            handles.Clear();
            if (auto appended = record.AppendHandles(handles); !appended) {
                return fail(appended.Error());
            }

            uint32 hits = 0;
            for (const ObjectHandle handle : handles) {
                if (!handle.IsNull() && InSortedTargets(&sortedView, handle)) {
                    ++hits;
                }
            }

            if (hits == 0) {
                continue;
            }

            accounted += hits;
            const bool required = (schema.flags & static_cast<uint32>(FieldFlags::Required)) != 0;
            if (auto pushed = out.TryPushBack(
                    StrongReferenceField{referrer.owner, schema.id, shape, hits, required});
                !pushed) {
                return fail(pushed.Error());
            }
        }

        if (accounted > referrer.edgeCount) {
            platform::Fatal("Reference fields hold more target edges than the type Trace visits");
        }

        if (accounted < referrer.edgeCount) {
            const auto rest = static_cast<uint32>(referrer.edgeCount - accounted);
            if (auto pushed = out.TryPushBack(
                    StrongReferenceField{referrer.owner, Guid{}, UndoReferenceShape::None, rest});
                !pushed) {
                return fail(pushed.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CaptureUndoReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle object, Guid field,
                                   UndoReferenceValue& out) noexcept {
    if (!out.IsEmpty() || &out.GetAllocator() != &registry.ObjectAllocator()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = registry.AcquireType(access, object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const usize position = lease.Value().FieldIndex(field);
    if (position == TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const UndoReferenceShape shape = ShapeOf(lease.Value().Schema().fields[position]);
    if (shape == UndoReferenceShape::None) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const PathStep step{field, 0, PathSelector::None};
    if (shape == UndoReferenceShape::Single) {
        FieldValue value(registry.ObjectAllocator());
        if (auto read = PathRead(registry, access, object, FieldPath(step), value); !read) {
            return read;
        }

        UndoReferenceAccess::Single(out) = value.reference;
    } else {
        // 준비 사본을 원소 수 읽기로 묶으면 지금 내용(배열 원소·Map 사본)이 사본에 담긴다.
        PreparedReferences stage(out.GetAllocator());
        auto counted =
            PathCount(registry, access, PathTarget(object).WithReferences(stage), FieldPath(step));
        if (!counted) {
            return Result<void>::Failure(counted.Error());
        }

        if (!stage.IsReady()) {
            platform::Fatal("A reference container field did not bind its prepared copy");
        }

        UndoReferenceAccess::Ops(out) = detail::PreparedReferencesAccess::Ops(stage);
        UndoReferenceAccess::ContainerAllocator(out) =
            detail::PreparedReferencesAccess::ContainerAllocator(stage);
        detail::PreparedReferencesAccess::SwapContent(stage, UndoReferenceAccess::Elements(out),
                                                      UndoReferenceAccess::Clone(out));
    }

    UndoReferenceAccess::Lease(out) = Move(lease.Value());
    UndoReferenceAccess::Field(out) = field;
    UndoReferenceAccess::Shape(out) = shape;
    return Result<void>::Success();
}

Result<void> RebindUndoReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle object, UndoReferenceValue& record) noexcept {
    if (record.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = registry.AcquireType(access, object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const usize position = lease.Value().FieldIndex(record.FieldId());
    if (position == TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    TypeLease& held = UndoReferenceAccess::Lease(record);
    if (&held.Schema() == &lease.Value().Schema()) {
        return Result<void>::Success();
    }

    // 기록한 필드와 지금 필드가 같은 모양·형식이어야 한다(단일 참조의 기대 타입, 컨테이너 원소·키
    // 형식 — 적용 때 경로가 대조하는 것을 미리 본다).
    const usize recorded = held.FieldIndex(record.FieldId());
    if (recorded == TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const FieldSchema& current = lease.Value().Schema().fields[position];
    if (ShapeOf(current) != record.Shape() ||
        !detail::SameFieldShape(held.Schema().fields[recorded], current)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (record.Shape() == UndoReferenceShape::Array || record.Shape() == UndoReferenceShape::Map) {
        // 사본 연산 표(Map은 컨테이너 allocator도)가 지금 컨테이너 형의 것과 같아야 적용
        // (UndoReferencePlan::Prepare)이 사본을 맞바꿀 수 있다.
        UndoReferenceValue probe(record.GetAllocator());
        if (auto captured =
                CaptureUndoReferences(registry, access, object, record.FieldId(), probe);
            !captured) {
            return captured;
        }

        if (UndoReferenceAccess::Ops(probe) != UndoReferenceAccess::Ops(record) ||
            (record.Shape() == UndoReferenceShape::Map &&
             UndoReferenceAccess::ContainerAllocator(probe) !=
                 UndoReferenceAccess::ContainerAllocator(record))) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    held = Move(lease.Value());
    return Result<void>::Success();
}

namespace detail {

UndoReferencePlan::UndoReferencePlan(Allocator& allocator) noexcept
    : allocator_(&allocator), targets_(allocator), edges_(allocator), counts_(allocator) {
}

UndoReferencePlan::~UndoReferencePlan() {
    Abandon();
    for (usize index = capacity_; index > 0; --index) {
        units_[index - 1].~Unit();
    }

    if (units_ != nullptr) {
        (void)allocator_->Deallocate(units_);
    }
}

Result<void> UndoReferencePlan::Reserve(usize count) noexcept {
    if (count == 0) {
        return Result<void>::Success();
    }

    auto memory = allocator_->Allocate(sizeof(Unit) * count, alignof(Unit));
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    units_ = static_cast<Unit*>(memory.Value());
    for (; capacity_ < count; ++capacity_) {
        ::new (units_ + capacity_) Unit(*allocator_);
    }

    return Result<void>::Success();
}

Result<void> UndoReferencePlan::Prepare(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        ObjectHandle object, Span<const Guid> fields,
                                        Span<UndoReferenceValue* const> records) noexcept {
    Abandon();
    if (fields.Size() > capacity_ || records.Size() != fields.Size()) {
        platform::Fatal("Undo reference plan was not reserved for this target");
    }

    for (usize index = 0; index < fields.Size(); ++index) {
        UndoReferenceValue* record = records[index];
        if (record == nullptr || record->IsEmpty() || !(record->FieldId() == fields[index])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Unit& unit = units_[count_++];
        unit.record = record;
        const PathStep step{fields[index], 0, PathSelector::None};
        if (record->Shape() == UndoReferenceShape::Single) {
            // 기록한 대상으로 바꿀 자리를 찾는다(되쓰기 — ReadOnly를 막지 않고, 새 대상의 생존과
            // 기대 타입은 경로 쓰기와 같이 본다).
            const ObjectHandle target = UndoReferenceAccess::Single(*record);
            // 지금 값과 같으면 바꾸지 않는다: 그대로 남는 대상은 이미 게시된 간선이라 재확인하지
            // 않는다(컨테이너의 AppendReferenceChanges와 같은 규칙 — 죽은 대상을 쥔 채 같은 값이면
            // 같은 객체의 다른 필드 undo를 막지 않는다).
            FieldValue current(registry.ObjectAllocator());
            if (auto read = PathRead(registry, access, object, FieldPath(step), current); !read) {
                return read;
            }

            if (current.reference == target) {
                unit.unchanged = true;
                unit.previous = target;
                continue;
            }

            FieldValue value(registry.ObjectAllocator());
            value.kind = ValueKind::ObjectReference;
            value.reference = target;
            detail::PathCursor cursor = detail::PathRunner::Make(
                registry, access, object, detail::PathOperation::Write, &value, nullptr, nullptr);
            detail::PathRunner::BindReference(cursor, unit.single);
            detail::PathRunner::AcceptRestoreWrites(cursor);
            if (auto located = detail::PathRunner::Run(cursor, FieldPath(step)); !located) {
                return located;
            }

            unit.previous = unit.single.Previous();
            if (!target.IsNull()) {
                if (auto pushed =
                        targets_.TryPushBack(BatchTargetCheck{target, unit.single.TargetType()});
                    !pushed) {
                    return pushed;
                }
            }

            if (auto pushed = edges_.TryPushBack(BatchEdgeChange{unit.previous, target}); !pushed) {
                return pushed;
            }

            continue;
        }

        // 살아 있는 컨테이너에 사본을 묶고(지금 내용) 사본 내용을 기록과 맞바꾼다.
        auto counted = PathCount(registry, access, PathTarget(object).WithReferences(unit.stage),
                                 FieldPath(step));
        if (!counted) {
            return Result<void>::Failure(counted.Error());
        }

        if (PreparedReferencesAccess::Ops(unit.stage) != UndoReferenceAccess::Ops(*record)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        // Map 사본은 컨테이너 allocator로 만들었다 — 다른 Registry의 기록이면 게시할 수 없다.
        if (PreparedReferencesAccess::ContainerAllocator(unit.stage) !=
            UndoReferenceAccess::ContainerAllocator(*record)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 이동은 원소 목록의 allocator를 옮기므로 기록과 사본의 allocator가 같아야 한다.
        if (&record->GetAllocator() != allocator_) {
            platform::Fatal("Undo reference record allocator differs from the apply allocator");
        }

        PreparedReferencesAccess::SwapContent(unit.stage, UndoReferenceAccess::Elements(*record),
                                              UndoReferenceAccess::Clone(*record));
        unit.swapped = true;
        if (auto prepared = unit.stage.PreparePublish(); !prepared) {
            return prepared;
        }

        if (auto appended = AppendReferenceChanges(unit.stage, counts_, targets_, edges_);
            !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

void UndoReferencePlan::Publish(ObjectBatchPublish& batch) noexcept {
    for (usize index = 0; index < count_; ++index) {
        Unit& unit = units_[index];
        if (unit.unchanged) {
            continue;
        }

        if (unit.record->Shape() == UndoReferenceShape::Single) {
            unit.single.Publish(batch, UndoReferenceAccess::Single(*unit.record));
        } else {
            unit.stage.Publish(batch);
        }
    }
}

void UndoReferencePlan::Commit() noexcept {
    for (usize index = 0; index < count_; ++index) {
        Unit& unit = units_[index];
        if (unit.record->Shape() == UndoReferenceShape::Single) {
            UndoReferenceAccess::Single(*unit.record) = unit.previous;
        }

        // 컨테이너 기록은 맞바꿀 때 이미 지금 내용을 받았다. 사본은 옛 버퍼·옛 Map을 반환한다.
        unit.swapped = false;
        unit.stage.Reset();
        unit.single.~PreparedReference();
        ::new (&unit.single) PreparedReference();
        unit.record = nullptr;
        unit.previous = {};
        unit.unchanged = false;
    }

    count_ = 0;
    targets_.Clear();
    edges_.Clear();
}

void UndoReferencePlan::Abandon() noexcept {
    for (usize index = 0; index < count_; ++index) {
        Unit& unit = units_[index];
        if (unit.swapped) {
            PreparedReferencesAccess::SwapContent(unit.stage,
                                                  UndoReferenceAccess::Elements(*unit.record),
                                                  UndoReferenceAccess::Clone(*unit.record));
            unit.swapped = false;
        }

        unit.stage.Reset();
        unit.single.~PreparedReference();
        ::new (&unit.single) PreparedReference();
        unit.record = nullptr;
        unit.previous = {};
        unit.unchanged = false;
    }

    count_ = 0;
    targets_.Clear();
    edges_.Clear();
}

} // namespace detail

} // namespace rocks

#endif
