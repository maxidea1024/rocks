#include "InputKeyCatalog.h"

#include "InputKeyLabels.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace {

// 목록에 놓을 키 종류 하나다. code는 first부터 end 앞까지다.
struct InputKeyRun {
    input::InputKeyKind kind;
    uint32 first;
    uint32 end;
};

// 목록 차례다. 같은 분류는 이어져 있어야 한다(EntriesOf). 키보드의 0은 Key::None이다. 마지막은
// 비우는 항목이다.
constexpr InputKeyRun InputKeyRuns[] = {
    {input::InputKeyKind::GamepadAxis, 0, input::GamepadAxisKeyCount},
    {input::InputKeyKind::GamepadButton, 0, input::GamepadButtonCount},
    {input::InputKeyKind::Keyboard, 1, input::KeyCount},
    {input::InputKeyKind::MouseAxis, 0, input::MouseAxisKeyCount},
    {input::InputKeyKind::MouseButton, 0, input::MouseButtonCount},
    {input::InputKeyKind::Touch, 0, input::MaxTouches},
    {input::InputKeyKind::Gesture, 0, input::TouchGestureCount},
    {input::InputKeyKind::None, 0, 1},
};

} // namespace

InputKeyCatalog::InputKeyCatalog(Allocator& allocator) noexcept : entries_(allocator) {
}

Result<void> InputKeyCatalog::TryBuild(const TextContextSnapshot& context) noexcept {
    Array<InputKeyEntry> entries(entries_.GetAllocator());
    for (const InputKeyRun& run : InputKeyRuns) {
        for (uint32 code = run.first; code < run.end; ++code) {
            InputKeyEntry entry(entries_.GetAllocator());
            entry.key = input::InputKey{run.kind, static_cast<uint16>(code)};
            entry.category = InputKeyCategoryOf(entry.key);
            entry.name = InputKeyDisplayName(entry.key);
            auto resolved = ResolveText(entry.name, context);
            if (!resolved) {
                return Result<void>::Failure(resolved.Error());
            }

            if (auto assigned = entry.shown.TryAssign(resolved.Value().value.View()); !assigned) {
                return assigned;
            }

            if (auto pushed = entries.TryPushBack(Move(entry)); !pushed) {
                return pushed;
            }
        }
    }

    entries_ = Move(entries);
    return Result<void>::Success();
}

Span<const InputKeyEntry> InputKeyCatalog::EntriesOf(InputKeyCategory category) const noexcept {
    usize first = 0;
    while (first < entries_.Size() && entries_[first].category != category) {
        ++first;
    }

    usize end = first;
    while (end < entries_.Size() && entries_[end].category == category) {
        ++end;
    }

    return Entries().Slice(first, end - first);
}

usize InputKeyCatalog::Find(input::InputKey key) const noexcept {
    const input::InputKey wanted = key.IsValid() ? key : input::InputKey{};
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].key == wanted) {
            return index;
        }
    }

    return entries_.Size();
}

Result<void> InputKeyCatalog::TryFind(const InputKeySearch& search,
                                      Array<uint32>& out) const noexcept {
    Array<uint32> found(out.GetAllocator());
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (!search.Matches(entries_[index].shown.View())) {
            continue;
        }

        if (auto pushed = found.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    out = Move(found);
    return Result<void>::Success();
}

} // namespace rocks::editor
