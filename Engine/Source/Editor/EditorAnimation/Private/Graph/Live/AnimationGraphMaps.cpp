#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMaps.h"

#include <Core/Containers/Span.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace animation_graph_maps {

Result<void> CopyMap(const AnimationGraphSourceMap& from, AnimationGraphSourceMap& to) noexcept {
    to.program = from.program;
    Result<void> copied = to.poses.TryAppend(from.poses.View());
    copied = copied ? to.blends.TryAppend(from.blends.View()) : Move(copied);
    copied = copied ? to.machines.TryAppend(from.machines.View()) : Move(copied);
    copied = copied ? to.states.TryAppend(from.states.View()) : Move(copied);
    copied = copied ? to.transitions.TryAppend(from.transitions.View()) : Move(copied);
    return copied ? to.values.TryAppend(from.values.View()) : Move(copied);
}

} // namespace animation_graph_maps

Result<void> AnimationGraphMaps::Add(const AnimationGraphSourceMap& map) noexcept {
    if (map.program == ContentHash{}) {
        return Result<void>::Success();
    }

    Known added(allocator_);
    if (auto copied = animation_graph_maps::CopyMap(map, added.map); !copied) {
        return copied;
    }

    if (auto reserved = known_.TryEnsureCapacity(known_.Size() + 1); !reserved) {
        return reserved;
    }

    const usize old = IndexOf(map.program);
    if (old != IndexNone) {
        (void)known_.TryRemoveAt(old);
    }

    added.version = ++lastVersion_;
    if (auto pushed = known_.TryPushBack(Move(added)); !pushed) {
        return pushed;
    }

    Trim();
    return Result<void>::Success();
}

void AnimationGraphMaps::SetApplied(const ContentHash& program) noexcept {
    if (applied_ == program) {
        return;
    }

    applied_ = program;
    Trim();
}

const AnimationGraphMaps::Known*
AnimationGraphMaps::Find(const ContentHash& program) const noexcept {
    const usize found = IndexOf(program);
    return found != IndexNone ? &known_[found] : nullptr;
}

void AnimationGraphMaps::Clear() noexcept {
    known_.Clear();
    applied_ = ContentHash{};
}

usize AnimationGraphMaps::IndexOf(const ContentHash& program) const noexcept {
    for (usize index = 0; index < known_.Size(); ++index) {
        if (known_[index].map.program == program) {
            return index;
        }
    }

    return IndexNone;
}

void AnimationGraphMaps::Trim() noexcept {
    const usize kept = MaxRecent + (IndexOf(applied_) != IndexNone ? 1 : 0);
    while (known_.Size() > kept) {
        // 적용한 것이 가장 오래됐으면 그다음 것이다.
        (void)known_.TryRemoveAt(known_[0].map.program == applied_ ? 1 : 0);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
