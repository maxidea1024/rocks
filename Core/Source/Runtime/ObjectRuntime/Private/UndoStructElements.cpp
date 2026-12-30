#include "UndoStructElements.h"
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ObjectRegistryInternal.h"

#include <Base/NumericLimits.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>

namespace rocks::detail {

using namespace registry_detail;

namespace {

// 복사한 블록은 적용 뒤 배열의 원소가 되므로 배열 원소와 같은 할당 tag를 쓴다.
constexpr uint32 RecordedElementTag = 0x53524145u; // 'SRAE'

// 참조 자리를 handle로 읽고 쓴다(ObjectRef<T>는 handle 하나만 담는다).
static_assert(sizeof(ObjectRef<Object>) == sizeof(ObjectHandle) &&
              alignof(ObjectRef<Object>) == alignof(ObjectHandle));

// 원소 struct 멤버 하나를 다루는 방법이다.
enum class MemberShape : uint8 {
    // 복사할 수 없다.
    Unsupported,
    // 값 연산 표로 복사한다.
    Value,
    // bit 멤버다.
    Bit,
    // ObjectRef<T>다.
    Reference,
    // 정적 배열 ObjectRef<T>[N]이다.
    ReferenceArray,
    // 강한 참조를 담은 중첩 struct다.
    Nested,
    // 강한 참조를 담은 중첩 struct의 정적 배열이다.
    NestedArray
};

MemberShape ShapeOfMember(const StructView& type, usize index) noexcept {
    const FieldSchema& field = type.Schema().fields[index];
    const RuntimeStructFieldOps& ops = type.FieldOps(index);
    if (ops.readBit != nullptr && ops.writeBit != nullptr) {
        return MemberShape::Bit;
    }

    if (ops.address == nullptr) {
        return MemberShape::Unsupported;
    }

    if (ops.value != nullptr && ops.value->copy != nullptr) {
        return MemberShape::Value;
    }

    const auto holdsReference = [&type, index]() noexcept {
        const StructView nested = type.FieldStruct(index);
        return !nested.IsEmpty() && nested.ContainsStrongReference();
    };
    switch (field.value.kind) {
    case ValueKind::ObjectReference:
        return MemberShape::Reference;
    case ValueKind::Struct:
        return holdsReference() ? MemberShape::Nested : MemberShape::Unsupported;
    case ValueKind::StaticArray:
        if (ops.element == nullptr) {
            return MemberShape::Unsupported;
        }

        if (field.element.kind == ValueKind::ObjectReference) {
            return MemberShape::ReferenceArray;
        }

        return field.element.kind == ValueKind::Struct && holdsReference()
                   ? MemberShape::NestedArray
                   : MemberShape::Unsupported;
    default:
        return MemberShape::Unsupported;
    }
}

// 멤버마다 destination(기본 생성한 값)에 source를 복사한다. CanRecordStructElement가 참인 형만
// 받는다.
Result<void> CopyMembers(const StructView& type, void* destination, void* source,
                         Allocator& allocator) noexcept {
    const usize count = type.Schema().fields.Size();
    for (usize index = 0; index < count; ++index) {
        const RuntimeStructFieldOps& ops = type.FieldOps(index);
        const MemberShape shape = ShapeOfMember(type, index);
        if (shape == MemberShape::Unsupported) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (shape == MemberShape::Bit) {
            ops.writeBit(destination, ops.readBit(source));
            continue;
        }

        void* const to = ops.address(destination);
        void* const from = ops.address(source);
        switch (shape) {
        case MemberShape::Value:
            if (auto copied = ops.value->copy(to, from, allocator); !copied) {
                return copied;
            }

            break;
        case MemberShape::Reference:
            *static_cast<ObjectHandle*>(to) = *static_cast<const ObjectHandle*>(from);
            break;
        case MemberShape::ReferenceArray:
            for (usize at = 0; void* const element = ops.element(from, at); ++at) {
                *static_cast<ObjectHandle*>(ops.element(to, at)) =
                    *static_cast<const ObjectHandle*>(element);
            }

            break;
        case MemberShape::Nested:
            if (auto copied = CopyMembers(type.FieldStruct(index), to, from, allocator); !copied) {
                return copied;
            }

            break;
        case MemberShape::NestedArray:
            for (usize at = 0; void* const element = ops.element(from, at); ++at) {
                if (auto copied = CopyMembers(type.FieldStruct(index), ops.element(to, at), element,
                                              allocator);
                    !copied) {
                    return copied;
                }
            }

            break;
        case MemberShape::Unsupported:
        case MemberShape::Bit:
            break;
        }
    }

    return Result<void>::Success();
}

// 새로 들어오는 대상을 고르는 상태다(AppendStructReferenceChanges).
struct ChangeCollector {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    HashMap<ObjectHandle, usize>& counts;
    Array<BatchTargetCheck>& targets;
    Array<BatchEdgeChange>& edges;
    ErrorCode error = ErrorCode::None;
};

// 대상이 살아 있고 멤버의 기대 타입인지 본다(그래프 로드·필드 쓰기와 같은 규칙). 지금 배열에
// 있던 대상(held)은 죽어 있어도 받지만, 살아 있으면 타입은 본다(멤버마다 기대 타입이 달라 다른
// 멤버로 옮겨 갈 수 있다).
Result<void> CheckTarget(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle handle, TypeId target, bool held) noexcept {
    auto actual = registry.AcquireType(access, handle);
    if (!actual) {
        return held ? Result<void>::Success() : Result<void>::Failure(actual.Error());
    }

    // 빈 기대 타입은 기반 Object다(ObjectRef<Object> — 필드 쓰기처럼 모든 객체를 받는다).
    if (target == TypeId{}) {
        return Result<void>::Success();
    }

    auto expected = registry.Types().AcquireReferenceTarget(target);
    if (!expected) {
        return Result<void>::Failure(expected.Error());
    }

    return actual.Value().SatisfiesReference(expected.Value())
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::TypeMismatch);
}

void CollectChange(void* user, ObjectHandle& handle, const FieldSchema&, TypeId target) noexcept {
    auto& state = *static_cast<ChangeCollector*>(user);
    if (state.error != ErrorCode::None || handle.IsNull()) {
        return;
    }

    usize* remaining = state.counts.Find(handle);
    const bool held = remaining != nullptr && *remaining != 0;
    Result<void> added = CheckTarget(state.registry, state.access, handle, target, held);
    if (added && held) {
        --*remaining;
        return;
    }

    if (added) {
        added = state.targets.TryPushBack(BatchTargetCheck{handle, nullptr});
    }

    if (added) {
        added = state.edges.TryPushBack(BatchEdgeChange{ObjectHandle{}, handle});
    }

    if (!added) {
        state.error = added.Error();
    }
}

// 값 멤버를 모두 무할당으로 맞바꿀 수 있는지다(CanRecordStructElement가 참인 형만 받는다).
bool CanSwapMembers(const StructView& type) noexcept {
    const usize count = type.Schema().fields.Size();
    for (usize index = 0; index < count; ++index) {
        const MemberShape shape = ShapeOfMember(type, index);
        if (shape == MemberShape::Value && type.FieldOps(index).value->swap == nullptr) {
            return false;
        }

        if ((shape == MemberShape::Nested || shape == MemberShape::NestedArray) &&
            !CanSwapMembers(type.FieldStruct(index))) {
            return false;
        }
    }

    return true;
}

// 같은 형의 두 값에서 짝이 맞는 멤버 자리를 스키마 순서로 방문한다(할당하지 않는다). visitor는
// Value(ops, live, recorded)·Bit(ops, live, recorded)·Reference(live, recorded, 기대 타입)를
// 가진다.
template <class Visitor>
void VisitMemberPairs(const StructView& type, void* live, void* recorded,
                      Visitor& visitor) noexcept {
    const usize count = type.Schema().fields.Size();
    for (usize index = 0; index < count; ++index) {
        const FieldSchema& field = type.Schema().fields[index];
        const RuntimeStructFieldOps& ops = type.FieldOps(index);
        const MemberShape shape = ShapeOfMember(type, index);
        if (shape == MemberShape::Unsupported) {
            platform::Fatal("A recorded struct holds a member that cannot be recorded");
        }

        if (shape == MemberShape::Bit) {
            visitor.Bit(ops, live, recorded);
            continue;
        }

        void* const here = ops.address(live);
        void* const there = ops.address(recorded);
        switch (shape) {
        case MemberShape::Value:
            visitor.Value(*ops.value, here, there);
            break;
        case MemberShape::Reference:
            visitor.Reference(*static_cast<ObjectHandle*>(here), *static_cast<ObjectHandle*>(there),
                              field.value.type);
            break;
        case MemberShape::ReferenceArray:
            for (usize at = 0; void* const element = ops.element(here, at); ++at) {
                visitor.Reference(*static_cast<ObjectHandle*>(element),
                                  *static_cast<ObjectHandle*>(ops.element(there, at)),
                                  field.element.type);
            }

            break;
        case MemberShape::Nested:
            VisitMemberPairs(type.FieldStruct(index), here, there, visitor);
            break;
        case MemberShape::NestedArray:
            for (usize at = 0; void* const element = ops.element(here, at); ++at) {
                VisitMemberPairs(type.FieldStruct(index), element, ops.element(there, at), visitor);
            }

            break;
        case MemberShape::Unsupported:
        case MemberShape::Bit:
            break;
        }
    }
}

// 바뀌는 참조 자리의 간선과 새 대상을 모은다(AppendStructSwapChanges).
struct SwapChangeCollector {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    Array<BatchTargetCheck>& targets;
    Array<BatchEdgeChange>& edges;
    ErrorCode error = ErrorCode::None;

    void Value(const RuntimeValueOps&, void*, void*) noexcept {
    }

    void Bit(const RuntimeStructFieldOps&, void*, void*) noexcept {
    }

    void Reference(ObjectHandle& live, ObjectHandle& recorded, TypeId target) noexcept {
        if (error != ErrorCode::None || live == recorded) {
            return;
        }

        Result<void> added = Result<void>::Success();
        if (!recorded.IsNull()) {
            added = CheckTarget(registry, access, recorded, target, false);
            if (added) {
                added = targets.TryPushBack(BatchTargetCheck{recorded, nullptr});
            }
        }

        if (added) {
            added = edges.TryPushBack(BatchEdgeChange{live, recorded});
        }

        if (!added) {
            error = added.Error();
        }
    }
};

} // namespace

// 묶음 게시 구간의 내부 게시 함수에 닿는 통로다.
struct UndoStructPublish {
    ObjectBatchPublish& batch;

    void Value(const RuntimeValueOps& ops, void* live, void* recorded) noexcept {
        ops.swap(live, recorded);
    }

    void Bit(const RuntimeStructFieldOps& ops, void* live, void* recorded) noexcept {
        const bool previous = ops.readBit(live);
        ops.writeBit(live, ops.readBit(recorded));
        ops.writeBit(recorded, previous);
    }

    void Reference(ObjectHandle& live, ObjectHandle& recorded, TypeId) noexcept {
        // 같은 자리는 선언하지 않았다(대상이 죽어 있을 수 있다).
        if (live == recorded) {
            return;
        }

        const ObjectHandle previous = live;
        batch.PublishHandle(live, recorded);
        recorded = previous;
    }

    // struct 자리 전체를 게시한다고 적는다(위치 검사와 변경 표지는 한 번이면 된다).
    void Begin(const StructView& type, void* live) noexcept {
        batch.PublishValue(live, type.StructOps().size, nullptr);
    }
};

Result<void> PreparedStructElementsAccess::Install(PreparedStructElements& stage,
                                                   Array<void*>& blocks) noexcept {
    // id와 게시 뒤 원소 수가 모두 uint32 안이어야 한다(PreparedStructElements::Append와 같은 한도).
    if (blocks.Size() >= NumericLimits<uint32>::Max() - stage.original_) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    if (auto reserved = stage.kept_.TryReserve(blocks.Size()); !reserved) {
        return reserved;
    }

    stage.kept_.Clear();
    Array<void*> held = Move(stage.added_);
    stage.added_ = Move(blocks);
    blocks = Move(held);
    for (usize index = 0; index < stage.added_.Size(); ++index) {
        (void)stage.kept_.TryPushBack(static_cast<uint32>(stage.original_ + index));
    }

    stage.addedKept_ = stage.added_.Size();
    stage.addedValidated_ = true;
    return Result<void>::Success();
}

void PreparedStructElementsAccess::Withdraw(PreparedStructElements& stage,
                                            Array<void*>& blocks) noexcept {
    Array<void*> held = Move(blocks);
    blocks = Move(stage.added_);
    stage.added_ = Move(held);
    stage.kept_.Clear();
    stage.addedKept_ = 0;
}

void PreparedStructElementsAccess::TakeRemoved(PreparedStructElements& stage,
                                               Array<void*>& blocks) noexcept {
    Array<void*> held = Move(blocks);
    blocks = Move(stage.removed_);
    stage.removed_ = Move(held);
}

bool CanRecordStructElement(const StructView& type) noexcept {
    if (type.IsEmpty() || type.ContainsWeakReference()) {
        return false;
    }

    const usize count = type.Schema().fields.Size();
    for (usize index = 0; index < count; ++index) {
        const MemberShape shape = ShapeOfMember(type, index);
        if (shape == MemberShape::Unsupported) {
            return false;
        }

        if ((shape == MemberShape::Nested || shape == MemberShape::NestedArray) &&
            !CanRecordStructElement(type.FieldStruct(index))) {
            return false;
        }
    }

    return true;
}

bool MatchesRecordedElements(const PreparedStructElements& stage, const StructElementOps& element,
                             const TypeLease& type) noexcept {
    const StructElementOps* const bound = PreparedStructElementsAccess::Element(stage);
    return bound != nullptr && bound->size == element.size &&
           bound->alignment == element.alignment &&
           &PreparedStructElementsAccess::ElementType(stage).Struct().Schema() ==
               &type.Struct().Schema();
}

Result<void> CloneStructElements(const PreparedStructElements& stage,
                                 Array<void*>& blocks) noexcept {
    const StructRefArrayStorage& storage = PreparedStructElementsAccess::Storage(stage);
    const StructElementOps& element = *PreparedStructElementsAccess::Element(stage);
    Allocator& allocator = *PreparedStructElementsAccess::ElementAllocator(stage);
    const StructView type = PreparedStructElementsAccess::ElementType(stage).Struct();
    if (auto reserved = blocks.TryReserve(blocks.Size() + storage.size); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < storage.size; ++index) {
        auto memory = allocator.Allocate(element.size, element.alignment, RecordedElementTag);
        if (!memory) {
            return Result<void>::Failure(memory.Error());
        }

        element.construct(memory.Value(), allocator);
        (void)blocks.TryPushBack(memory.Value());
        if (auto copied = CopyMembers(type, memory.Value(), storage.blocks[index], allocator);
            !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

void DestroyStructElements(Array<void*>& blocks, const StructElementOps& element,
                           Allocator& allocator) noexcept {
    for (usize remaining = blocks.Size(); remaining != 0; --remaining) {
        void* const block = blocks[remaining - 1];
        element.destroy(block);
        ReleaseContainerMemory(allocator, block);
    }

    blocks.Clear();
}

void VisitStructReferences(const StructView& type, void* block, StructReferenceVisitor visit,
                           void* user) noexcept {
    const usize count = type.Schema().fields.Size();
    for (usize index = 0; index < count; ++index) {
        const FieldSchema& field = type.Schema().fields[index];
        const RuntimeStructFieldOps& ops = type.FieldOps(index);
        switch (ShapeOfMember(type, index)) {
        case MemberShape::Reference:
            visit(user, *static_cast<ObjectHandle*>(ops.address(block)), field, field.value.type);
            break;
        case MemberShape::ReferenceArray: {
            void* const array = ops.address(block);
            for (usize at = 0; void* const element = ops.element(array, at); ++at) {
                visit(user, *static_cast<ObjectHandle*>(element), field, field.element.type);
            }

            break;
        }
        case MemberShape::Nested:
            VisitStructReferences(type.FieldStruct(index), ops.address(block), visit, user);
            break;
        case MemberShape::NestedArray: {
            void* const array = ops.address(block);
            for (usize at = 0; void* const element = ops.element(array, at); ++at) {
                VisitStructReferences(type.FieldStruct(index), element, visit, user);
            }

            break;
        }
        case MemberShape::Unsupported:
        case MemberShape::Value:
        case MemberShape::Bit:
            break;
        }
    }
}

Result<void> AppendStructReferenceChanges(ObjectRegistry& registry,
                                          const ObjectAccessContext& access,
                                          const PreparedStructElements& stage,
                                          HashMap<ObjectHandle, usize>& counts,
                                          Array<BatchTargetCheck>& targets,
                                          Array<BatchEdgeChange>& edges) noexcept {
    counts.Clear();
    for (const ObjectHandle removed : stage.RemovedReferences()) {
        auto found = counts.FindOrAdd(removed, usize{0});
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        ++*found.Value().value;
    }

    ChangeCollector state{registry, access, counts, targets, edges};
    const StructView type = PreparedStructElementsAccess::ElementType(stage).Struct();
    for (void* const block : PreparedStructElementsAccess::Added(stage)) {
        VisitStructReferences(type, block, &CollectChange, &state);
        if (state.error != ErrorCode::None) {
            return Result<void>::Failure(state.error);
        }
    }

    // 짝을 찾지 못하고 남은 옛 대상이 빠지는 간선이다.
    for (const ObjectHandle removed : stage.RemovedReferences()) {
        if (usize* remaining = counts.Find(removed); remaining != nullptr && *remaining != 0) {
            --*remaining;
            if (auto pushed = edges.TryPushBack(BatchEdgeChange{removed, ObjectHandle{}});
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

bool CanRecordStruct(const StructView& type) noexcept {
    return !type.IsEmpty() && type.ContainsStrongReference() && CanRecordStructElement(type) &&
           CanSwapMembers(type);
}

Result<void*> CloneStruct(const StructView& type, void* source, Allocator& allocator) noexcept {
    const RuntimeStructOps& ops = type.StructOps();
    auto memory = allocator.Allocate(ops.size, ops.alignment, RecordedElementTag);
    if (!memory) {
        return memory;
    }

    if (auto made = ConstructValue(ops, memory.Value(), allocator); !made) {
        ReleaseContainerMemory(allocator, memory.Value());
        return Result<void*>::Failure(made.Error());
    }

    if (auto copied = CopyMembers(type, memory.Value(), source, allocator); !copied) {
        DestroyStruct(type, memory.Value(), allocator);
        return Result<void*>::Failure(copied.Error());
    }

    return memory;
}

void DestroyStruct(const StructView& type, void* block, Allocator& allocator) noexcept {
    type.StructOps().destroy(block);
    ReleaseContainerMemory(allocator, block);
}

Result<void> AppendStructSwapChanges(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     const StructView& type, void* live, void* recorded,
                                     Array<BatchTargetCheck>& targets,
                                     Array<BatchEdgeChange>& edges) noexcept {
    SwapChangeCollector collector{registry, access, targets, edges};
    VisitMemberPairs(type, live, recorded, collector);
    return collector.error == ErrorCode::None ? Result<void>::Success()
                                              : Result<void>::Failure(collector.error);
}

void SwapStructMembers(ObjectBatchPublish& batch, const StructView& type, void* live,
                       void* recorded) noexcept {
    UndoStructPublish publish{batch};
    publish.Begin(type, live);
    VisitMemberPairs(type, live, recorded, publish);
}

} // namespace rocks::detail

#endif
