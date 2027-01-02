#include "RootLinks.h"

#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

// owner 하나의 끊기 문맥이다(UndoReferenceValue::ReplaceTargets의 user).
struct RootLinkCut {
    Span<const RootNode> nodes{};
    uint32 root = OutsideRoots;
};

// 기록할 수 없는 모양의 참조가 다른 루트를 가리키는지 본다. 그런 참조는 어디를 가리키는지 알 수
// 없고 대상 집합을 가리키는 수만 알 수 있다. 서로 다른 두 루트는 번호의 어느 비트가 다르므로,
// 비트마다 한쪽 루트의 노드만 대상으로 모아 다른 쪽 루트의 owner가 나오는지 본다.
Result<void> CheckHiddenLinks(Allocator& allocator, World& world,
                              Span<const RootNode> nodes) noexcept {
    uint32 last = 0;
    for (const RootNode& node : nodes) {
        last = math::Max(last, node.root);
    }

    Array<ObjectHandle> targets(allocator);
    Array<StrongReferenceField> found(allocator);
    if (auto reserved = targets.TryReserve(nodes.Size()); !reserved) {
        return reserved;
    }

    for (uint32 rest = last, bit = 0; rest != 0; rest >>= 1, ++bit) {
        for (uint32 side = 0; side < 2; ++side) {
            targets.Clear();
            found.Clear();
            for (const RootNode& node : nodes) {
                if (((node.root >> bit) & 1u) == side) {
                    (void)targets.TryPushBack(node.handle); // 예약했다
                }
            }

            if (auto collected =
                    CollectStrongReferrers(world.Objects(), world.Access(), targets.View(), found);
                !collected) {
                return collected;
            }

            for (const StrongReferenceField& entry : found) {
                const uint32 root = RootOf(nodes, entry.owner);
                if (entry.shape != UndoReferenceShape::None || root == OutsideRoots ||
                    ((root >> bit) & 1u) == side) {
                    continue;
                }

                Log::Warning(LogEditorBackend,
                             "Object #{Slot} holds {Count} strong reference(s) to other new actors "
                             "in a shape that cannot be recorded for undo",
                             entry.owner.slot, entry.edgeCount);
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        }
    }

    return Result<void>::Success();
}

// 다른 루트의 노드면 끊는다.
ObjectHandle CutOtherRoots(void* user, ObjectHandle handle) noexcept {
    const auto& cut = *static_cast<const RootLinkCut*>(user);
    const uint32 root = RootOf(cut.nodes, handle);
    return root == OutsideRoots || root == cut.root ? handle : ObjectHandle{};
}

ObjectHandle MapRootLink(void* user, ObjectHandle handle) noexcept {
    return static_cast<const ObjectRemapTable*>(user)->Map(handle);
}

} // namespace

RootLinks::RootLinks(Allocator& allocator, World& world) noexcept
    : allocator_(allocator), world_(world), owners_(allocator) {
}

Result<void> RootLinks::Collect(Allocator& allocator, World& world, Span<const RootNode> nodes,
                                Array<UniquePtr<RootLinkOwner>>& out) noexcept {
    ObjectRegistry& registry = world.Objects();
    Array<ObjectHandle> targets(allocator);
    if (auto reserved = targets.TryReserve(nodes.Size()); !reserved) {
        return reserved;
    }

    for (const RootNode& node : nodes) {
        (void)targets.TryPushBack(node.handle); // 예약했다
    }

    Array<StrongReferenceField> found(allocator);
    if (auto collected = CollectStrongReferrers(registry, world.Access(), targets.View(), found);
        !collected) {
        return collected;
    }

    bool hidden = false;
    for (const StrongReferenceField& entry : found) {
        RootLinkCut cut{nodes, RootOf(nodes, entry.owner)};
        // 바깥 owner(Level의 Actor 목록 등)의 참조는 끊지 않는다.
        if (cut.root == OutsideRoots) {
            continue;
        }

        // 자기 루트 안만 가리키면 끊을 것이 없다. 아래에서 한 번에 가린다.
        if (entry.shape == UndoReferenceShape::None) {
            hidden = true;
            continue;
        }

        auto value = UniquePtr<UndoReferenceValue>::TryMake(allocator, registry.ObjectAllocator());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto captured = CaptureUndoReferences(registry, world.Access(), entry.owner,
                                                  entry.field, *value.Value());
            !captured) {
            return captured;
        }

        const usize count = value.Value()->ReplaceTargets(&CutOtherRoots, &cut);
        if (count == 0) {
            continue;
        }

        if (entry.required) {
            Log::Warning(LogEditorBackend,
                         "Object #{Slot} holds {Count} strong reference(s) to another new actor in "
                         "a Required field, which undo cannot clear",
                         entry.owner.slot, count);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        // 항목은 owner마다 이어져 있다.
        if (out.IsEmpty() || !(out.Last()->owner == entry.owner)) {
            auto made = UniquePtr<RootLinkOwner>::TryMake(allocator, allocator);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            made.Value()->owner = entry.owner;
            if (auto pushed = out.TryPushBack(Move(made.Value())); !pushed) {
                return pushed;
            }
        }

        RootLinkOwner& owner = *out.Last();
        if (auto pushed = owner.fields.TryPushBack(entry.field); !pushed) {
            return pushed;
        }

        if (auto pushed = owner.values.TryPushBack(Move(value.Value())); !pushed) {
            return pushed;
        }
    }

    return hidden ? CheckHiddenLinks(allocator, world, nodes) : Result<void>::Success();
}

Result<void> RootLinks::Swap(Allocator& allocator, World& world, RootLinkOwner& entry) noexcept {
    Array<UndoReferenceValue*> values(allocator);
    if (auto reserved = values.TryReserve(entry.values.Size()); !reserved) {
        return reserved;
    }

    for (const UniquePtr<UndoReferenceValue>& value : entry.values) {
        // 그 사이 형이 새 revision을 등록했으면 지금 형에 다시 묶는다(같으면 무동작).
        if (auto rebound =
                RebindUndoReferences(world.Objects(), world.Access(), entry.owner, *value);
            !rebound) {
            return rebound;
        }

        (void)values.TryPushBack(value.Get()); // 예약했다
    }

    UndoTarget target;
    target.object = entry.owner;
    target.referenceFields = entry.fields.View();
    target.references = Span<UndoReferenceValue* const>(values.Data(), values.Size());
    return AssignDetachedValues(world.Objects(), world.Access(), target);
}

Result<void> RootLinks::Check(Allocator& allocator, World& world,
                              Span<const RootNode> nodes) noexcept {
    Array<UniquePtr<RootLinkOwner>> found(allocator);
    return Collect(allocator, world, nodes, found);
}

Result<void> RootLinks::Cut(Span<const RootNode> nodes) noexcept {
    Array<UniquePtr<RootLinkOwner>> found(allocator_);
    if (auto collected = Collect(allocator_, world_, nodes, found); !collected) {
        return collected;
    }

    if (auto reserved = owners_.TryReserve(owners_.Size() + found.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < found.Size(); ++index) {
        auto swapped = Swap(allocator_, world_, *found[index]);
        if (swapped) {
            continue;
        }

        // 쓴 owner를 되돌린다.
        for (usize written = 0; written < index; ++written) {
            if (auto reverted = Swap(allocator_, world_, *found[written]); !reverted) {
                Log::Error(LogEditorBackend,
                           "References cut in object #{Slot} could not be written back ({Error})",
                           found[written]->owner.slot, ErrorCodeName(reverted.Error()));
            }
        }

        return swapped;
    }

    for (UniquePtr<RootLinkOwner>& entry : found) {
        (void)owners_.TryPushBack(Move(entry)); // 예약했다
    }

    return Result<void>::Success();
}

Result<void> RootLinks::Restore() noexcept {
    ErrorCode firstError = ErrorCode::None;
    usize kept = 0;
    for (usize index = 0; index < owners_.Size(); ++index) {
        auto swapped = Swap(allocator_, world_, *owners_[index]);
        if (swapped) {
            continue;
        }

        Log::Warning(LogEditorBackend,
                     "References from object #{Slot} to other restored actors could not be written "
                     "({Error})",
                     owners_[index]->owner.slot, ErrorCodeName(swapped.Error()));
        firstError = firstError == ErrorCode::None ? swapped.Error() : firstError;
        if (kept != index) {
            owners_[kept] = Move(owners_[index]);
        }

        ++kept;
    }

    (void)owners_.TryResize(kept); // 축소는 실패하지 않는다
    return firstError == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(firstError);
}

bool RootLinks::RemapObjects(const ObjectRemapTable& table) noexcept {
    bool changed = false;
    // 뺀 항목의 노드다. 다시 쓸 객체가 없다.
    for (usize index = owners_.Size(); index > 0; --index) {
        if (table.IsEnded(owners_[index - 1]->owner)) {
            (void)owners_.TryRemoveAt(index - 1, 1);
            changed = true;
        }
    }

    for (UniquePtr<RootLinkOwner>& entry : owners_) {
        const ObjectHandle mapped = table.Map(entry->owner);
        changed = changed || mapped != entry->owner;
        entry->owner = mapped;
        for (UniquePtr<UndoReferenceValue>& value : entry->values) {
            changed =
                value->ReplaceTargets(&MapRootLink, const_cast<ObjectRemapTable*>(&table)) != 0 ||
                changed;
        }
    }

    return changed;
}

} // namespace rocks::editor::detail
