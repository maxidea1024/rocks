#include "OutlinerFolderPicker.h"

#include "OutlinerFolderActions.h"
#include "OutlinerModel.h"
#include "OutlinerView.h"

namespace rocks::editor {

OutlinerFolderPicker::OutlinerFolderPicker(Allocator& allocator, const OutlinerModel& model,
                                           SharedPtr<ui::TextShaper> shaper) noexcept
    : OutlinerPicker(allocator, Move(shaper), "Move To"), model_(model), moved_(allocator),
      candidates_(allocator) {
}

OutlinerFolderPicker::~OutlinerFolderPicker() noexcept = default;

Result<void> OutlinerFolderPicker::Initialize(Span<const Guid> moved,
                                              Delegate<void(const Guid&)>&& onPicked) noexcept {
    if (onPicked_.IsBound()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!onPicked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = moved_.TryAppend(moved); !copied) {
        return copied;
    }

    onPicked_ = Move(onPicked);
    return InitializePicker();
}

Result<void> OutlinerFolderPicker::Collect(StringView search,
                                           Array<OutlinerPickerEntry>& out) noexcept {
    auto collected = OutlinerFolderActions::MoveCandidates(PickerAllocator(), model_.Folders(),
                                                           moved_.View(), search, candidates_);
    for (usize index = 0; collected && index < candidates_.Size(); ++index) {
        OutlinerPickerEntry entry(PickerAllocator());
        entry.icon = OutlinerFolderIcon;
        entry.iconColor = OutlinerFolderIconColor;
        collected = entry.name.TryAssign(candidates_[index].path.View());
        if (collected) {
            collected = out.TryPushBack(Move(entry));
        }
    }

    return collected;
}

void OutlinerFolderPicker::OnPicked(usize index) noexcept {
    // 부르는 동안 메뉴가 닫혀 후보가 바뀔 수 있다 — 값을 먼저 꺼낸다.
    const Guid folder = candidates_[index].id;
    onPicked_.Execute(folder);
}

} // namespace rocks::editor
