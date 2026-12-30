#include "ContextActionPlan.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace {

bool HasGuid(Span<const Guid> values, const Guid& id) noexcept {
    for (const Guid& value : values) {
        if (value == id) {
            return true;
        }
    }

    return false;
}

// bindings가 가리키는 액션을 처음 나온 차례로 모은다(빈 액션과 이미 있는 것은 뺀다).
Result<void> AppendBoundActions(Span<const input::InputBinding> bindings,
                                Array<Guid>& actions) noexcept {
    for (const input::InputBinding& binding : bindings) {
        if (binding.action == Guid{} || HasGuid(actions.View(), binding.action)) {
            continue;
        }

        if (auto pushed = actions.TryPushBack(binding.action); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// current[index]와 같은 객체가 앞에 있는지다.
bool AppearsEarlier(Span<const ContextActionEntry> current, usize index) noexcept {
    for (usize earlier = 0; earlier < index; ++earlier) {
        if (current[earlier].object == current[index].object) {
            return true;
        }
    }

    return false;
}

} // namespace

ContextActionPlan::ContextActionPlan(Allocator& allocator) noexcept
    : kept_(allocator), missing_(allocator) {
}

Result<void> ContextActionPlan::TryBuild(const input::InputContextData& data,
                                         Span<const ContextActionEntry> current) noexcept {
    Array<Guid> bound(missing_.GetAllocator());
    if (auto appended = AppendBoundActions(data.bindings.View(), bound); !appended) {
        return appended;
    }

    for (const input::InputProfileBindings& profile : data.profileOverrides) {
        if (auto appended = AppendBoundActions(profile.bindings.View(), bound); !appended) {
            return appended;
        }
    }

    Array<uint32> kept(kept_.GetAllocator());
    for (usize index = 0; index < current.Size(); ++index) {
        const ContextActionEntry& entry = current[index];
        const bool wanted = entry.embedded || HasGuid(bound.View(), entry.id);
        if (entry.object.IsNull() || !wanted || AppearsEarlier(current, index)) {
            continue;
        }

        if (auto pushed = kept.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    Array<Guid> missing(missing_.GetAllocator());
    for (const Guid& action : bound) {
        bool held = false;
        for (const uint32 index : kept) {
            held = held || current[index].id == action;
        }

        if (held) {
            continue;
        }

        if (auto pushed = missing.TryPushBack(action); !pushed) {
            return pushed;
        }
    }

    kept_ = Move(kept);
    missing_ = Move(missing);
    currentCount_ = current.Size();
    return Result<void>::Success();
}

} // namespace rocks::editor
