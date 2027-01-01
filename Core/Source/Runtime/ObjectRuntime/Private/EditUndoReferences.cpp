#include "EditUndoReferences.h"
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PropertyPathInternal.h"
#include "UndoStructElements.h"

#include <Base/PlacementNew.h>
#include <Core/Algorithms.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

// undo 참조 기록이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 ST4c3a): 강한 참조
// 최상위 필드(ObjectRef·ObjectRefArray·ObjectRefMap과 참조를 담은 struct·StructRefArray)의 내용을
// 기록하고, ApplyUndo가 대입 묶음(리플렉션 B9i3c)의 참조 게시 경로로 값 자리와 한 묶음에서
// 맞바꾼다.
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

    static const TypeLease& Lease(const UndoReferenceValue& value) noexcept {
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

    static Array<void*>& Blocks(UndoReferenceValue& value) noexcept {
        return value.blocks_;
    }

    static const StructElementOps*& Element(UndoReferenceValue& value) noexcept {
        return value.element_;
    }

    static TypeLease& ElementType(UndoReferenceValue& value) noexcept {
        return value.elementType_;
    }
};

} // namespace detail

namespace {

using detail::PreparedStructElementsAccess;
using detail::UndoReferenceAccess;

// 최상위 필드 position의 강한 참조 모양이다(받지 않는 모양은 None). 강한 참조를 담은 struct의
// 배열은 StructRefArray뿐이다(값 배열 Array<S>는 강한 참조를 담지 못한다).
UndoReferenceShape ShapeOf(const TypeLease& type, usize position) noexcept {
    const FieldSchema& field = type.Schema().fields[position];
    switch (field.value.kind) {
    case ValueKind::ObjectReference:
        return UndoReferenceShape::Single;
    case ValueKind::Array: {
        if (field.element.kind == ValueKind::ObjectReference) {
            return UndoReferenceShape::Array;
        }

        const StructView element = type.FieldStruct(position);
        return field.element.kind == ValueKind::Struct && !element.IsEmpty() &&
                       element.ContainsStrongReference()
                   ? UndoReferenceShape::StructArray
                   : UndoReferenceShape::None;
    }
    case ValueKind::Map:
        return field.element.kind == ValueKind::ObjectReference ? UndoReferenceShape::Map
                                                                : UndoReferenceShape::None;
    case ValueKind::Struct:
        return detail::CanRecordStruct(type.FieldStruct(position)) ? UndoReferenceShape::Struct
                                                                   : UndoReferenceShape::None;
    default:
        return UndoReferenceShape::None;
    }
}

// 두 준비 연산 표가 같은 컨테이너 형식의 것인지다. 표는 thunk를 인스턴스화한 모듈마다 따로 생기므로
// 주소가 다르면 형식 이름으로 견준다(Docs/Design/ChangeNotification.ko.md CN-D32 "모듈 사이의 같은
// 형식" — 이름이 없으면 다르다고 본다). Map 키 enum의 등록은 SameKeyEnum이 따로 본다.
bool SameContainerType(const detail::ReferenceStageOps* left,
                       const detail::ReferenceStageOps* right) noexcept {
    return left == right || (left != nullptr && right != nullptr && !left->typeName.IsEmpty() &&
                             left->typeName == right->typeName);
}

// 두 필드의 Map 키 enum이 같은 등록의 것인지다(둘 다 enum 키가 아니어도 참). 새 revision enum은
// 바탕 형이 다를 수 있어 사본의 배치를 믿을 수 없다(값 상자의 키 enum 대조와 같은 규칙).
bool SameKeyEnum(const TypeLease& left, usize leftField, const TypeLease& right,
                 usize rightField) noexcept {
    return left.FieldKeyEnum(leftField) == right.FieldKeyEnum(rightField);
}

// Struct 모양 기록의 struct 등록이다(기록이 쥔 클래스 lease의 필드 — 그 lease가 수명을 지킨다).
StructView RecordedStruct(const UndoReferenceValue& record) noexcept {
    const TypeLease& lease = UndoReferenceAccess::Lease(record);
    return lease.FieldStruct(lease.FieldIndex(record.FieldId()));
}

// 최상위 필드 하나의 경로를 묶는다(step의 수명 동안 유효하다).
PropertyPath FieldPath(const PathStep& step) noexcept {
    return PropertyPath{Span<const PathStep>(&step, 1), {}};
}

// object의 StructRefArray 필드에 stage를 묶고 원소를 기록할 수 있는지 본다. 돌려준 고정이 사는
// 동안 배열은 바뀌지 않는다(고정을 먼저 잡고 묶는다). 오류: 고정·묶기 오류, 원소가 대상 밖이면
// Unsupported.
Result<EncodePin> BindRecordedElements(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle object, Guid field,
                                       PreparedStructElements& stage) noexcept {
    auto pin = registry.PinForEncode(access, object);
    if (!pin) {
        return pin;
    }

    const PathStep step{field, 0, PathSelector::None};
    if (auto bound = PathPrepareStructElements(registry, access, object, FieldPath(step), stage);
        !bound) {
        return Result<EncodePin>::Failure(bound.Error());
    }

    if (!detail::CanRecordStructElement(
            PreparedStructElementsAccess::ElementType(stage).Struct())) {
        return Result<EncodePin>::Failure(ErrorCode::Unsupported);
    }

    return pin;
}

// StructRefArray 필드의 원소를 복사해 기록한다(17.11절 ST4c3a2). 실패하면 out은 빈 기록이다.
Result<void> CaptureStructElements(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle object, Guid field,
                                   UndoReferenceValue& out) noexcept {
    PreparedStructElements stage(out.GetAllocator());
    auto pin = BindRecordedElements(registry, access, object, field, stage);
    if (!pin) {
        return Result<void>::Failure(pin.Error());
    }

    auto elementType = PreparedStructElementsAccess::ElementType(stage).Clone();
    if (!elementType) {
        return Result<void>::Failure(elementType.Error());
    }

    // 도중에 실패해도 Reset이 붙인 블록을 반환할 수 있게 연산 표를 먼저 담는다.
    UndoReferenceAccess::Element(out) = PreparedStructElementsAccess::Element(stage);
    UndoReferenceAccess::ElementType(out) = Move(elementType.Value());
    UndoReferenceAccess::ContainerAllocator(out) =
        PreparedStructElementsAccess::ElementAllocator(stage);
    auto cloned = detail::CloneStructElements(stage, UndoReferenceAccess::Blocks(out));
    if (!cloned) {
        out.Reset();
    }

    return cloned;
}

// object의 최상위 struct 필드 field의 값 자리다(객체 저장소 안). 자리를 읽는 동안의 고정은 호출자가
// 쥔다. 오류: 접근·생존 오류, 객체 밖 필드 Unsupported.
Result<void*> LocateStructField(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle object, Guid field) noexcept {
    void* place = nullptr;
    const PathStep step{field, 0, PathSelector::None};
    detail::PathCursor cursor = detail::PathRunner::Make(
        registry, access, object, detail::PathOperation::Detach, nullptr, nullptr, nullptr);
    detail::PathRunner::BindPlace(cursor, place);
    if (auto located = detail::PathRunner::Run(cursor, FieldPath(step)); !located) {
        return Result<void*>::Failure(located.Error());
    }

    if (place == nullptr) {
        platform::Fatal("A struct field did not report its place");
    }

    return Result<void*>::Success(place);
}

// struct 필드의 사본 하나를 기록한다(17.11절 ST4c3a3). type은 필드의 struct다. 실패하면 out은 빈
// 기록이다.
Result<void> CaptureStruct(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle object, Guid field, const StructView& type,
                           UndoReferenceValue& out) noexcept {
    // 사본의 할당 콜백이 원본을 바꾸지 못하게 고정을 먼저 잡는다.
    auto pin = registry.PinForEncode(access, object);
    if (!pin) {
        return Result<void>::Failure(pin.Error());
    }

    auto place = LocateStructField(registry, access, object, field);
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    Array<void*>& blocks = UndoReferenceAccess::Blocks(out);
    if (auto reserved = blocks.TryReserve(1); !reserved) {
        return reserved;
    }

    auto block = detail::CloneStruct(type, place.Value(), out.GetAllocator());
    if (!block) {
        return Result<void>::Failure(block.Error());
    }

    (void)blocks.TryPushBack(block.Value());
    UndoReferenceAccess::ContainerAllocator(out) = &out.GetAllocator();
    return Result<void>::Success();
}

// 원소 안 handle을 out에 붙이는 방문 상태다.
struct HandleCollector {
    Array<ObjectHandle>& out;
    ErrorCode error = ErrorCode::None;
};

void CollectHandle(void* user, ObjectHandle& handle, const FieldSchema&, TypeId) noexcept {
    auto& state = *static_cast<HandleCollector*>(user);
    if (state.error == ErrorCode::None) {
        if (auto pushed = state.out.TryPushBack(handle); !pushed) {
            state.error = pushed.Error();
        }
    }
}

// 원소 안 handle을 바꾸는 방문 상태다(ReplaceTargets).
struct HandleReplacer {
    ObjectHandle (*replace)(void* user, ObjectHandle handle) noexcept;
    void* user;
    usize count = 0;
};

void ReplaceHandle(void* user, ObjectHandle& handle, const FieldSchema&, TypeId) noexcept {
    auto& state = *static_cast<HandleReplacer*>(user);
    if (handle.IsNull()) {
        return;
    }

    const ObjectHandle next = state.replace(state.user, handle);
    if (!(next == handle)) {
        handle = next;
        ++state.count;
    }
}

} // namespace

void UndoReferenceValue::Reset() noexcept {
    if (clone_ != nullptr) {
        ops_->destroyClone(clone_);
        clone_ = nullptr;
    }

    if (shape_ == UndoReferenceShape::Struct) {
        detail::DestroyStruct(RecordedStruct(*this), blocks_[0], *containerAllocator_);
        blocks_.Clear();
    }

    if (element_ != nullptr) {
        detail::DestroyStructElements(blocks_, *element_, *containerAllocator_);
        element_ = nullptr;
    }

    elementType_ = TypeLease{};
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

    if (shape_ == UndoReferenceShape::StructArray) {
        HandleCollector state{out};
        for (void* const block : blocks_) {
            detail::VisitStructReferences(elementType_.Struct(), block, &CollectHandle, &state);
        }

        return state.error == ErrorCode::None ? Result<void>::Success()
                                              : Result<void>::Failure(state.error);
    }

    if (shape_ == UndoReferenceShape::Struct) {
        HandleCollector state{out};
        detail::VisitStructReferences(RecordedStruct(*this), blocks_[0], &CollectHandle, &state);
        return state.error == ErrorCode::None ? Result<void>::Success()
                                              : Result<void>::Failure(state.error);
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
    case UndoReferenceShape::StructArray: {
        HandleReplacer state{replace, user};
        for (void* const block : blocks_) {
            detail::VisitStructReferences(elementType_.Struct(), block, &ReplaceHandle, &state);
        }

        return state.count;
    }
    case UndoReferenceShape::Struct: {
        HandleReplacer state{replace, user};
        detail::VisitStructReferences(RecordedStruct(*this), blocks_[0], &ReplaceHandle, &state);
        return state.count;
    }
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

// 원소 안에서 대상 집합을 가리키는 handle을 센다.
struct ReferenceCounter {
    const Span<const ObjectHandle>* sorted;
    uint32 hits = 0;
    // 맞은 멤버 중 Required가 있는지다.
    bool required = false;
};

void CountTarget(void* user, ObjectHandle& handle, const FieldSchema& field, TypeId) noexcept {
    auto& state = *static_cast<ReferenceCounter*>(user);
    if (!handle.IsNull() &&
        InSortedTargets(const_cast<Span<const ObjectHandle>*>(state.sorted), handle)) {
        ++state.hits;
        state.required =
            state.required || (field.flags & static_cast<uint32>(FieldFlags::Required)) != 0;
    }
}

// StructRefArray 필드 하나에서 센다(원소를 복사하지 않는다). 기록할 수 없는 원소면 Unsupported다.
Result<void> CountStructTargets(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle object, Guid field, ReferenceCounter& out) noexcept {
    PreparedStructElements stage(registry.ObjectAllocator());
    auto pin = BindRecordedElements(registry, access, object, field, stage);
    if (!pin) {
        return Result<void>::Failure(pin.Error());
    }

    const StructView type = PreparedStructElementsAccess::ElementType(stage).Struct();
    const detail::StructRefArrayStorage& storage = PreparedStructElementsAccess::Storage(stage);
    for (uint32 index = 0; index < storage.size; ++index) {
        detail::VisitStructReferences(type, storage.blocks[index], &CountTarget, &out);
    }

    return Result<void>::Success();
}

// 강한 참조를 담은 struct 필드 하나에서 센다(복사하지 않는다). 객체 밖 필드면 Unsupported다.
Result<void> CountStructFieldTargets(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle object, Guid field, const StructView& type,
                                     ReferenceCounter& out) noexcept {
    auto place = LocateStructField(registry, access, object, field);
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    // 방문은 할당도 콜백도 하지 않으므로 고정하지 않아도 값이 바뀌지 않는다.
    detail::VisitStructReferences(type, place.Value(), &CountTarget, &out);
    return Result<void>::Success();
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
        for (usize position = 0; position < fields.Size(); ++position) {
            const FieldSchema& schema = fields[position];
            const UndoReferenceShape shape = ShapeOf(lease.Value(), position);
            if (shape == UndoReferenceShape::None) {
                continue;
            }

            uint32 hits = 0;
            bool required = false;
            if (shape == UndoReferenceShape::StructArray || shape == UndoReferenceShape::Struct) {
                ReferenceCounter counter{&sortedView};
                if (auto counted =
                        shape == UndoReferenceShape::Struct
                            ? CountStructFieldTargets(registry, access, referrer.owner, schema.id,
                                                      lease.Value().FieldStruct(position), counter)
                            : CountStructTargets(registry, access, referrer.owner, schema.id,
                                                 counter);
                    !counted) {
                    // 기록할 수 없는 원소의 간선은 아래에서 모양 None으로 남는다.
                    if (counted.Error() == ErrorCode::Unsupported) {
                        continue;
                    }

                    return fail(counted.Error());
                }

                hits = counter.hits;
                required = counter.required;
            } else {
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

                for (const ObjectHandle handle : handles) {
                    if (!handle.IsNull() && InSortedTargets(&sortedView, handle)) {
                        ++hits;
                    }
                }
            }

            if (hits == 0) {
                continue;
            }

            accounted += hits;
            required = required || (schema.flags & static_cast<uint32>(FieldFlags::Required)) != 0;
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

    const UndoReferenceShape shape = ShapeOf(lease.Value(), position);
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
    } else if (shape == UndoReferenceShape::StructArray) {
        if (auto captured = CaptureStructElements(registry, access, object, field, out);
            !captured) {
            return captured;
        }
    } else if (shape == UndoReferenceShape::Struct) {
        if (auto captured = CaptureStruct(registry, access, object, field,
                                          lease.Value().FieldStruct(position), out);
            !captured) {
            return captured;
        }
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
    if (ShapeOf(lease.Value(), position) != record.Shape() ||
        !detail::SameFieldShape(held.Schema().fields[recorded], current) ||
        !SameKeyEnum(held, recorded, lease.Value(), position)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (record.Shape() == UndoReferenceShape::StructArray) {
        // 원소 struct가 다시 적재됐으면 기록 블록은 옛 배치다 — 배열에 넣을 수 없다.
        PreparedStructElements probe(record.GetAllocator());
        auto pin = BindRecordedElements(registry, access, object, record.FieldId(), probe);
        if (!pin) {
            return Result<void>::Failure(pin.Error());
        }

        if (!detail::MatchesRecordedElements(probe, *UndoReferenceAccess::Element(record),
                                             UndoReferenceAccess::ElementType(record)) ||
            PreparedStructElementsAccess::ElementAllocator(probe) !=
                UndoReferenceAccess::ContainerAllocator(record)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        UndoReferenceAccess::Element(record) = PreparedStructElementsAccess::Element(probe);
    }

    // 같은 TypeId라도 다시 적재된 struct는 배치가 다를 수 있다 — 같은 등록일 때만 맞바꿀 수 있다.
    if (record.Shape() == UndoReferenceShape::Struct &&
        &held.FieldStruct(recorded).Schema() != &lease.Value().FieldStruct(position).Schema()) {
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

        if (!SameContainerType(UndoReferenceAccess::Ops(probe), UndoReferenceAccess::Ops(record)) ||
            (record.Shape() == UndoReferenceShape::Map &&
             UndoReferenceAccess::ContainerAllocator(probe) !=
                 UndoReferenceAccess::ContainerAllocator(record))) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        // 지금 컨테이너의 표를 쥔다(다른 모듈이 만든 같은 형식의 표일 수 있다).
        UndoReferenceAccess::Ops(record) = UndoReferenceAccess::Ops(probe);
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

        if (record->Shape() == UndoReferenceShape::StructArray) {
            if (auto planned = PrepareElements(registry, access, object, FieldPath(step), unit);
                !planned) {
                return planned;
            }

            continue;
        }

        if (record->Shape() == UndoReferenceShape::Struct) {
            if (auto planned = PrepareStruct(registry, access, object, unit); !planned) {
                return planned;
            }

            continue;
        }

        // 살아 있는 컨테이너에 사본을 묶고(지금 내용) 사본 내용을 기록과 맞바꾼다.
        auto counted = PathCount(registry, access, PathTarget(object).WithReferences(unit.stage),
                                 FieldPath(step));
        if (!counted) {
            return Result<void>::Failure(counted.Error());
        }

        if (!SameContainerType(PreparedReferencesAccess::Ops(unit.stage),
                               UndoReferenceAccess::Ops(*record))) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        // 다시 묶지 않고 다른 revision 객체에 쓰는 Map 기록이다(AssignDetachedValues). 키 enum의
        // 등록도 같아야 한다.
        if (record->Shape() == UndoReferenceShape::Map) {
            const TypeLease& held = UndoReferenceAccess::Lease(*record);
            auto current = registry.AcquireType(access, object);
            if (!current) {
                return Result<void>::Failure(current.Error());
            }

            const usize recorded = held.FieldIndex(fields[index]);
            const usize position = current.Value().FieldIndex(fields[index]);
            if (&held.Schema() != &current.Value().Schema() &&
                (recorded == TypeLease::NoField || position == TypeLease::NoField ||
                 !SameKeyEnum(held, recorded, current.Value(), position))) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }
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

Result<void> UndoReferencePlan::PrepareElements(ObjectRegistry& registry,
                                                const ObjectAccessContext& access,
                                                ObjectHandle object, PropertyPath path,
                                                Unit& unit) noexcept {
    UndoReferenceValue& record = *unit.record;
    PreparedStructElements& elements = unit.elements;
    if (auto bound = PathPrepareStructElements(registry, access, object, path, elements); !bound) {
        return bound;
    }

    if (!MatchesRecordedElements(elements, *UndoReferenceAccess::Element(record),
                                 UndoReferenceAccess::ElementType(record))) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // 블록은 배열 allocator로 만들었다 — 다른 Registry의 기록이면 게시할 수 없다.
    if (PreparedStructElementsAccess::ElementAllocator(elements) !=
        UndoReferenceAccess::ContainerAllocator(record)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (&record.GetAllocator() != allocator_) {
        platform::Fatal("Undo reference record allocator differs from the apply allocator");
    }

    if (auto installed =
            PreparedStructElementsAccess::Install(elements, UndoReferenceAccess::Blocks(record));
        !installed) {
        return installed;
    }

    unit.swapped = true;
    // 다시 묶기가 지울 원소와 넣을 원소의 참조를 모은다.
    if (auto bound = PathPrepareStructElements(registry, access, object, path, elements); !bound) {
        return bound;
    }

    if (auto prepared = elements.PreparePublish(); !prepared) {
        return prepared;
    }

    return AppendStructReferenceChanges(registry, access, elements, counts_, targets_, edges_);
}

Result<void> UndoReferencePlan::PrepareStruct(ObjectRegistry& registry,
                                              const ObjectAccessContext& access,
                                              ObjectHandle object, Unit& unit) noexcept {
    UndoReferenceValue& record = *unit.record;
    // 값 멤버의 버퍼가 객체로 옮겨 가므로 이 Registry의 객체 allocator로 만든 사본이어야 한다.
    if (UndoReferenceAccess::ContainerAllocator(record) != &registry.ObjectAllocator()) {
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

    const StructView type = RecordedStruct(record);
    const StructView current = lease.Value().FieldStruct(position);
    if (lease.Value().Schema().fields[position].value.kind != ValueKind::Struct ||
        current.IsEmpty() || &current.Schema() != &type.Schema()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // 간선을 모으는 동안의 할당 콜백이 struct 안 배열의 원소를 바꾸지 못하게 고정한다. 게시는
    // 고정된 객체를 받지 않으므로 이 함수가 끝나면 놓는다.
    auto pin = registry.PinForEncode(access, object);
    if (!pin) {
        return Result<void>::Failure(pin.Error());
    }

    auto place = LocateStructField(registry, access, object, record.FieldId());
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    unit.place = place.Value();
    return AppendStructSwapChanges(registry, access, type, unit.place,
                                   UndoReferenceAccess::Blocks(record)[0], counts_, targets_,
                                   edges_);
}

void UndoReferencePlan::Publish(ObjectBatchPublish& batch) noexcept {
    for (usize index = 0; index < count_; ++index) {
        Unit& unit = units_[index];
        if (unit.unchanged) {
            continue;
        }

        if (unit.record->Shape() == UndoReferenceShape::Single) {
            unit.single.Publish(batch, UndoReferenceAccess::Single(*unit.record));
        } else if (unit.record->Shape() == UndoReferenceShape::StructArray) {
            unit.elements.Publish(batch);
        } else if (unit.record->Shape() == UndoReferenceShape::Struct) {
            SwapStructMembers(batch, RecordedStruct(*unit.record), unit.place,
                              UndoReferenceAccess::Blocks(*unit.record)[0]);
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
        } else if (unit.record->Shape() == UndoReferenceShape::StructArray) {
            PreparedStructElementsAccess::TakeRemoved(unit.elements,
                                                      UndoReferenceAccess::Blocks(*unit.record));
        }

        // 컨테이너와 struct 기록은 맞바꿀 때 이미 지금 내용을 받았다. 사본은 옛 버퍼·옛 Map을
        // 반환한다.
        unit.swapped = false;
        unit.stage.Reset();
        unit.elements.Reset();
        unit.single.~PreparedReference();
        ::new (&unit.single) PreparedReference();
        unit.record = nullptr;
        unit.previous = {};
        unit.place = nullptr;
        unit.unchanged = false;
    }

    count_ = 0;
    targets_.Clear();
    edges_.Clear();
}

void UndoReferencePlan::Abandon() noexcept {
    for (usize index = 0; index < count_; ++index) {
        Unit& unit = units_[index];
        if (unit.swapped && unit.record->Shape() == UndoReferenceShape::StructArray) {
            PreparedStructElementsAccess::Withdraw(unit.elements,
                                                   UndoReferenceAccess::Blocks(*unit.record));
            unit.swapped = false;
        } else if (unit.swapped) {
            PreparedReferencesAccess::SwapContent(unit.stage,
                                                  UndoReferenceAccess::Elements(*unit.record),
                                                  UndoReferenceAccess::Clone(*unit.record));
            unit.swapped = false;
        }

        unit.stage.Reset();
        unit.elements.Reset();
        unit.single.~PreparedReference();
        ::new (&unit.single) PreparedReference();
        unit.record = nullptr;
        unit.previous = {};
        unit.place = nullptr;
        unit.unchanged = false;
    }

    count_ = 0;
    targets_.Clear();
    edges_.Clear();
}

} // namespace detail

} // namespace rocks

#endif
