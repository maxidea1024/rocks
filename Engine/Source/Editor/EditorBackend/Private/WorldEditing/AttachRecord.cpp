#include "AttachRecord.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <Object/ObjectRegistry.h>
#include <World/Component.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

// SceneComponent::relativeTransform의 필드다. 부착이 함께 쓴다.
Guid RelativeTransformField() noexcept {
    constexpr StringView Name("relativeTransform");
    for (const FieldSchema& field : GeneratedType<SceneComponent>::Schema().fields) {
        if (StringView(field.toolName.Data(), field.toolName.Size()) == Name) {
            return field.id;
        }
    }

    return {};
}

StringView SocketOf(const AttachState& state) noexcept {
    return StringView(state.socket.Data(), state.socket.Size());
}

// 기록한 값을 그대로 되쓰므로 성분 비교다(q와 -q는 다르다 — 같은 값만 같다).
bool SameTransform(const Transform& left, const Transform& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

// 부모가 없으면 색인은 뜻이 없다(17.11절 c3 리뷰 — 형제 순서).
bool SameState(const AttachState& left, const AttachState& right) noexcept {
    return left.parent == right.parent && SocketOf(left) == SocketOf(right) &&
           SameTransform(left.relative, right.relative) &&
           (left.parent.IsNull() || left.index == right.index);
}

// 부착 항목이 다룰 수 있는 객체인지다(lifecycle이 Alive이고 Component 파괴 대기가 아님 — 17.11절
// c3 리뷰 중 3).
bool IsLive(World& world, ObjectHandle handle) noexcept {
    auto state = world.Objects().InspectLifecycle(world.Access(), handle);
    if (!state || state.Value() != ObjectLifecycle::Alive) {
        return false;
    }

    auto component = world.GetComponentState(handle);
    return component && component.Value() != ComponentState::PendingDestroy;
}

} // namespace

AttachRecord::AttachRecord(Allocator& allocator, World& world) noexcept
    : allocator_(allocator), world_(world), entries_(allocator) {
}

Result<usize> AttachRecord::IndexIn(ObjectHandle parent, ObjectHandle child) noexcept {
    return world_.With<SceneComponent>(parent, [child](SceneComponent& scene) noexcept {
        const Span<const ObjectHandle> children = scene.Children();
        for (usize index = 0; index < children.Size(); ++index) {
            if (children[index] == child) {
                return Result<usize>::Success(index);
            }
        }

        // 부모 목록에 없는 자식은 World 계층이 어긋났다.
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    });
}

Result<void> AttachRecord::Read(ObjectHandle child, AttachState& out) noexcept {
    // socket은 확보한 자리 안이면 할당하지 않는다(바꾼 뒤 읽기).
    auto read = world_.With<SceneComponent>(child, [&out](SceneComponent& scene) noexcept {
        out.parent = scene.Parent();
        out.relative = scene.RelativeTransform();
        out.index = 0;
        out.socket.Clear();
        const StringView socket = scene.AttachSocketName();
        if (auto appended =
                out.socket.TryAppend(Span<const char>(socket.Data(), socket.ByteCount()));
            !appended) {
            return Result<void>::Failure(appended.Error());
        }

        return Result<void>::Success();
    });
    if (!read || out.parent.IsNull()) {
        return read;
    }

    auto index = IndexIn(out.parent, child);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    out.index = index.Value();
    return Result<void>::Success();
}

template <class Change>
Result<bool> AttachRecord::Record(ObjectHandle child, StringView afterSocket,
                                  Change&& change) noexcept {
    // 바꾸기 전에 항목·두 socket 자리를 모두 확보한다(바꾼 뒤에는 할당하지 않는다).
    if (auto room = entries_.TryReserve(entries_.Size() + 1); !room) {
        return Result<bool>::Failure(room.Error());
    }

    auto made = UniquePtr<AttachEntry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<bool>::Failure(made.Error());
    }

    AttachEntry& entry = *made.Value();
    entry.child = child;
    if (auto read = Read(child, entry.before); !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (auto room = entry.after.socket.TryReserve(afterSocket.ByteCount()); !room) {
        return Result<bool>::Failure(room.Error());
    }

    if (auto changed = change(); !changed) {
        return Result<bool>::Failure(changed.Error());
    }

    if (auto read = Read(child, entry.after); !read) {
        // 바꾼 뒤 읽지 못하면(계약상 없다) 되돌리고 알린다 — 기록 없는 변경을 남기지 않는다.
        (void)MoveTo(child, entry.before);
        return Result<bool>::Failure(read.Error());
    }

    if (SameState(entry.before, entry.after)) {
        return Result<bool>::Success(false);
    }

    (void)entries_.TryPushBack(Move(made.Value()));
    return Result<bool>::Success(true);
}

Result<bool> AttachRecord::Attach(ObjectHandle child, ObjectHandle parent,
                                  const AttachmentRules& rules, StringView socket,
                                  usize index) noexcept {
    return Record(child, socket, [&]() noexcept {
        auto attached = world_.With<SceneComponent>(child, [&](SceneComponent& scene) noexcept {
            return scene.AttachTo(parent, rules, socket);
        });
        if (!attached || index == AttachAtEnd) {
            return attached;
        }

        // 붙은 뒤 자리를 옮긴다(UE 승격의 AttachChildren.Insert). 같은 목록 안이라 실패는 계약
        // 위반뿐이다 — 떼어 되돌리지 않고 알린다(Record가 바꾼 상태를 기록하지 않는다).
        return world_.With<SceneComponent>(parent, [&](SceneComponent& scene) noexcept {
            return scene.ReorderChild(child, index);
        });
    });
}

Result<bool> AttachRecord::Detach(ObjectHandle child, AttachmentRule rule) noexcept {
    auto parent = world_.With<SceneComponent>(
        child, [](SceneComponent& scene) noexcept { return scene.Parent(); });
    if (!parent) {
        return Result<bool>::Failure(parent.Error());
    }

    if (parent.Value().IsNull()) {
        return Result<bool>::Success(false);
    }

    return Record(child, StringView(), [&]() noexcept {
        return world_.With<SceneComponent>(
            child, [rule](SceneComponent& scene) noexcept { return scene.Detach(rule); });
    });
}

Result<void> AttachRecord::AddCurrent(ObjectHandle child) noexcept {
    auto made = UniquePtr<AttachEntry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->child = child;
    if (auto read = ReadCurrent(*made.Value()); !read) {
        return read;
    }

    if (made.Value()->before.parent.IsNull()) {
        return Result<void>::Success();
    }

    return entries_.TryPushBack(Move(made.Value()));
}

Result<void> AttachRecord::RefreshCurrent() noexcept {
    for (UniquePtr<AttachEntry>& entry : entries_) {
        if (!IsLive(world_, entry->child)) {
            continue;
        }

        if (auto read = ReadCurrent(*entry); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> AttachRecord::ReadCurrent(AttachEntry& entry) noexcept {
    if (auto read = Read(entry.child, entry.before); !read) {
        return read;
    }

    // 나타낼 수 없는 World 값(shear)이면 상대 값을 그대로 둔다 — 없애기 직전의 자리일 뿐이다.
    entry.after.relative = entry.before.relative;
    auto world = world_.With<SceneComponent>(
        entry.child, [](SceneComponent& scene) noexcept { return scene.TryWorldTransform(); });
    if (world) {
        entry.after.relative = world.Value();
    }

    return Result<void>::Success();
}

Result<bool> AttachRecord::MoveTo(ObjectHandle child, const AttachState& state) noexcept {
    // 지금 상태가 목표와 같으면 건너뛴다. 색인은 부모 목록을 본다.
    auto current = world_.With<SceneComponent>(child, [&state](SceneComponent& scene) noexcept {
        return scene.Parent() == state.parent && scene.AttachSocketName() == SocketOf(state) &&
               SameTransform(scene.RelativeTransform(), state.relative);
    });
    if (!current) {
        return Result<bool>::Failure(current.Error());
    }

    if (current.Value()) {
        if (state.parent.IsNull()) {
            return Result<bool>::Success(false);
        }

        auto index = IndexIn(state.parent, child);
        if (!index) {
            return Result<bool>::Failure(index.Error());
        }

        if (index.Value() == state.index) {
            return Result<bool>::Success(false);
        }
    }

    // 기록한 상태를 통지 없이 되쓴다(값 기록을 남기지 않는다 — 17.11절 c3 리뷰 중 1).
    auto restored = world_.With<SceneComponent>(child, [&state](SceneComponent& scene) noexcept {
        return scene.RestoreAttachment(state.parent, SocketOf(state), state.relative, state.index);
    });
    if (!restored) {
        return Result<bool>::Failure(restored.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> AttachRecord::MoveAll(bool toAfter) noexcept {
    moved_ = 0;
    ErrorCode firstError = ErrorCode::None;
    const usize count = entries_.Size();
    for (usize order = 0; order < count; ++order) {
        // 뒤 상태는 앞에서부터, 전 상태는 뒤에서부터다(같은 child의 여러 항목이 순서대로 거친다).
        const AttachEntry& entry = *entries_[toAfter ? order : count - 1 - order];
        const AttachState& target = toAfter ? entry.after : entry.before;
        // 기록 밖에서 없어진 child·부모는 이 기록이 다룰 수 없다 — 그 항목만 건너뛴다(표시를
        // 남기지 않는다 — 되살리기가 나중에 성공하면 다시 옮긴다).
        if (!IsLive(world_, entry.child) ||
            (!target.parent.IsNull() && !IsLive(world_, target.parent))) {
            Log::Warning(LogEditorBackend,
                         "Scene component #{Slot} or its recorded parent is not alive; its "
                         "recorded attachment is skipped",
                         entry.child.slot);
            continue;
        }

        auto moved = MoveTo(entry.child, target);
        if (!moved) {
            Log::Warning(LogEditorBackend,
                         "Scene component #{Slot} could not be re-attached ({Error})",
                         entry.child.slot, ErrorCodeName(moved.Error()));
            firstError = firstError == ErrorCode::None ? moved.Error() : firstError;
            continue;
        }

        moved_ += moved.Value() ? 1 : 0;
    }

    return firstError == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(firstError);
}

Result<void> AttachRecord::CheckApply() const noexcept {
    return world_.CheckSettle();
}

Result<void> AttachRecord::Apply(bool toRedoSide) noexcept {
    // toRedoSide는 적용 뒤 기록이 쥘 쪽이다(undo면 참 — World는 전 상태로 간다).
    return MoveAll(!toRedoSide);
}

usize AttachRecord::AppendChanged(Array<ObjectHandle>&, Array<ObjectHandle>&) const noexcept {
    return moved_;
}

bool AttachRecord::Covers(ObjectHandle) const noexcept {
    return false;
}

bool AttachRecord::DropsEntry(AttachEntry& entry, const ObjectRemapTable& table) noexcept {
    if (table.IsEnded(entry.child) || table.IsEnded(entry.after.parent)) {
        return true;
    }

    if (!table.IsEnded(entry.before.parent)) {
        return false;
    }

    // 지금 없는 child는 되살아날 때 붙을 부모만 잃었다. 없애기 직전에 뗀 World 자리로 되살린다.
    // 살아 있는 child에 그렇게 하면 undo가 child를 지금 부모에서 떼어 낸다.
    if (!entry.after.parent.IsNull() || IsLive(world_, entry.child)) {
        return true;
    }

    entry.before.parent = {};
    entry.before.socket.Clear();
    entry.before.relative = entry.after.relative;
    entry.before.index = 0;
    return false;
}

Result<bool> AttachRecord::RemapObjects(const ObjectRemapTable& table) noexcept {
    bool changed = false;
    for (usize index = entries_.Size(); index > 0; --index) {
        AttachEntry& entry = *entries_[index - 1];
        changed = changed || table.IsEnded(entry.before.parent);
        if (DropsEntry(entry, table)) {
            (void)entries_.TryRemoveAt(index - 1, 1);
            changed = true;
        }
    }

    const auto remap = [&table, &changed](ObjectHandle& handle) noexcept {
        const ObjectHandle mapped = table.Map(handle);
        changed = changed || mapped != handle;
        handle = mapped;
    };

    for (UniquePtr<AttachEntry>& entry : entries_) {
        remap(entry->child);
        remap(entry->before.parent);
        remap(entry->after.parent);
    }

    return Result<bool>::Success(changed);
}

usize AttachRecord::BoxCount() const noexcept {
    return entries_.Size();
}

Span<const ObjectHandle> AttachRecord::Objects() const noexcept {
    return {};
}

void AttachRecord::VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept {
    for (const UniquePtr<AttachEntry>& entry : entries_) {
        visitor.Visit(entry->child);
        if (!entry->before.parent.IsNull()) {
            visitor.Visit(entry->before.parent);
        }

        if (!entry->after.parent.IsNull()) {
            visitor.Visit(entry->after.parent);
        }
    }
}

Result<void> AttachRecord::VisitClaims(StepClaimVisitor& visitor) const noexcept {
    const Guid transform = RelativeTransformField();
    for (const UniquePtr<AttachEntry>& entry : entries_) {
        visitor.Visit(StepClaim{entry->child, AttachmentClaimField, StepClaimKind::Write});
        visitor.Visit(StepClaim{entry->child, transform, StepClaimKind::Write});
        if (!entry->before.parent.IsNull()) {
            visitor.Visit(StepClaim{entry->before.parent, {}, StepClaimKind::Use});
        }

        if (!entry->after.parent.IsNull()) {
            visitor.Visit(StepClaim{entry->after.parent, {}, StepClaimKind::Use});
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor::detail
