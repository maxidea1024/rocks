#include "AttachRecord.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Diagnostics/Log.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

StringView SocketOf(const AttachState& state) noexcept {
    return StringView(state.socket.Data(), state.socket.Size());
}

// 기록한 값을 그대로 되쓰므로 성분 비교다(q와 -q는 다르다 — 같은 값만 같다).
bool SameTransform(const Transform& left, const Transform& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

bool SameState(const AttachState& left, const AttachState& right) noexcept {
    return left.parent == right.parent && SocketOf(left) == SocketOf(right) &&
           SameTransform(left.relative, right.relative);
}

} // namespace

AttachRecord::AttachRecord(Allocator& allocator, World& world) noexcept
    : allocator_(allocator), world_(world), entries_(allocator) {
}

Result<void> AttachRecord::Read(ObjectHandle child, AttachState& out) noexcept {
    // socket은 확보한 자리 안이면 할당하지 않는다(바꾼 뒤 읽기).
    return world_.With<SceneComponent>(child, [&out](SceneComponent& scene) noexcept {
        out.parent = scene.Parent();
        out.relative = scene.RelativeTransform();
        out.socket.Clear();
        const StringView socket = scene.AttachSocketName();
        if (auto appended =
                out.socket.TryAppend(Span<const char>(socket.Data(), socket.ByteCount()));
            !appended) {
            return Result<void>::Failure(appended.Error());
        }

        return Result<void>::Success();
    });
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

    auto changed = world_.With<SceneComponent>(child, change);
    if (!changed) {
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
                                  const AttachmentRules& rules, StringView socket) noexcept {
    return Record(child, socket, [&](SceneComponent& scene) noexcept {
        return scene.AttachTo(parent, rules, socket);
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

    return Record(child, StringView(),
                  [rule](SceneComponent& scene) noexcept { return scene.Detach(rule); });
}

Result<bool> AttachRecord::MoveTo(ObjectHandle child, const AttachState& state) noexcept {
    return world_.With<SceneComponent>(child, [&state](SceneComponent& scene) noexcept {
        const bool sameParent =
            scene.Parent() == state.parent && scene.AttachSocketName() == SocketOf(state);
        if (sameParent && SameTransform(scene.RelativeTransform(), state.relative)) {
            return Result<bool>::Success(false);
        }

        // 부모를 바꿀 때는 상대 값을 유지하고, 상대 Transform은 기록한 값으로 따로 되쓴다.
        if (!sameParent) {
            const Result<void> parented =
                state.parent.IsNull()
                    ? scene.Detach(AttachmentRule::KeepRelative)
                    : scene.AttachTo(state.parent, AttachmentRules::KeepRelativeTransform(),
                                     SocketOf(state));
            if (!parented) {
                return Result<bool>::Failure(parented.Error());
            }
        }

        if (!SameTransform(scene.RelativeTransform(), state.relative)) {
            if (auto set = scene.SetRelativeTransform(state.relative); !set) {
                return Result<bool>::Failure(set.Error());
            }
        }

        return Result<bool>::Success(true);
    });
}

Result<void> AttachRecord::MoveAll(bool toAfter) noexcept {
    moved_ = 0;
    ErrorCode firstError = ErrorCode::None;
    const usize count = entries_.Size();
    for (usize order = 0; order < count; ++order) {
        // 뒤 상태는 앞에서부터, 전 상태는 뒤에서부터다(같은 child의 여러 항목이 순서대로 거친다).
        const AttachEntry& entry = *entries_[toAfter ? order : count - 1 - order];
        auto moved = MoveTo(entry.child, toAfter ? entry.after : entry.before);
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

usize AttachRecord::BoxCount() const noexcept {
    return entries_.Size();
}

Span<const ObjectHandle> AttachRecord::Objects() const noexcept {
    return {};
}

} // namespace rocks::editor::detail
