#include "ActorVisibilityStep.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

namespace rocks::editor::detail {

ActorVisibilityStep::ActorVisibilityStep(Allocator& allocator, WorldDocument& document,
                                         bool hidden) noexcept
    : document_(document), actors_(allocator), hidden_(hidden) {
}

Result<void> ActorVisibilityStep::Init(Span<const ObjectHandle> actors) noexcept {
    return actors_.TryAppend(actors);
}

Result<void> ActorVisibilityStep::CheckApply() const noexcept {
    return document_.GetWorld().CheckSettle();
}

Result<void> ActorVisibilityStep::Apply(bool toRedoSide) noexcept {
    changed_ = 0;
    if (settled_ && redoSide_ == toRedoSide) {
        return Result<void>::Success();
    }

    const bool hidden = toRedoSide ? !hidden_ : hidden_;
    World& world = document_.GetWorld();
    Result<void> applied = Result<void>::Success();
    for (const ObjectHandle handle : actors_) {
        if (!world.HasActor(handle)) {
            continue;
        }

        auto changed = world.With<Actor>(handle, [hidden](Actor& actor) noexcept {
            const bool differs = actor.IsTemporarilyHiddenInEditor() != hidden;
            actor.SetTemporarilyHiddenInEditor(hidden);
            return differs;
        });
        if (changed) {
            changed_ += changed.Value() ? 1u : 0u;
        } else if (changed.Error() != ErrorCode::Destroyed &&
                   changed.Error() != ErrorCode::StaleHandle && applied) {
            applied = Result<void>::Failure(changed.Error());
        }
    }

    if (changed_ != 0) {
        document_.NoteVisibilityChanged();
    }

    // 일부만 바꾸고 실패했으면 어느 방향이든 다시 모두 맞춘다(이미 그 값인 Actor는 그대로다).
    settled_ = applied.IsOk();
    redoSide_ = toRedoSide;
    return applied;
}

usize ActorVisibilityStep::AppendChanged(Array<ObjectHandle>& revived,
                                         Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_;
}

bool ActorVisibilityStep::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

Result<bool> ActorVisibilityStep::RemapObjects(const ObjectRemapTable& table) noexcept {
    bool changed = false;
    usize kept = 0;
    for (usize index = 0; index < actors_.Size(); ++index) {
        const ObjectHandle mapped = table.Map(actors_[index]);
        changed = changed || mapped != actors_[index];
        if (!mapped.IsNull()) {
            actors_[kept++] = mapped;
        }
    }

    (void)actors_.TryResize(kept); // 축소는 실패하지 않는다
    return Result<bool>::Success(changed);
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
