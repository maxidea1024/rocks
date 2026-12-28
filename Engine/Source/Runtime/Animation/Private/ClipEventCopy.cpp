#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <Core/Move.h>

// 클립 이벤트의 깊은 복사다(Docs/Design/AnimationComposition 8.8절).
namespace rocks {

Result<ClipEvent> CloneClipEvent(const ClipEvent& event, Allocator& allocator) noexcept {
    ClipEvent copy;
    if (auto copied = GeneratedType<ClipEvent>::CopyValue(copy, event, allocator); !copied) {
        return Result<ClipEvent>::Failure(copied.Error());
    }

    return Result<ClipEvent>::Success(Move(copy));
}

Result<void> CopyClipEvents(Span<const ClipEvent> events, Array<ClipEvent>& out) noexcept {
    if (auto reserved = out.TryEnsureCapacity(out.Size() + events.Size()); !reserved) {
        return reserved;
    }

    for (const ClipEvent& event : events) {
        auto copy = CloneClipEvent(event, out.GetAllocator());
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        // 앞에서 자리를 잡았다.
        (void)out.TryPushBack(Move(copy.Value()));
    }

    return Result<void>::Success();
}

bool HasClipEventSettings(Span<const ClipEvent> events) noexcept {
    for (const ClipEvent& event : events) {
        if (!event.settings.IsEmpty()) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
