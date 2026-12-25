#include "OutlinerActorPicker.h"

#include "../LevelEditorLog.h"
#include "OutlinerActions.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>

namespace rocks::editor {

OutlinerActorPicker::OutlinerActorPicker(Allocator& allocator, EditorLevelSession& session,
                                         TypeRegistry* types,
                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : OutlinerPicker(allocator, Move(shaper), "Attach To"), session_(session), types_(types),
      selected_(allocator), candidates_(allocator), classIcons_(allocator) {
}

OutlinerActorPicker::~OutlinerActorPicker() noexcept = default;

Result<void> OutlinerActorPicker::Initialize(Span<const ObjectHandle> selected,
                                             Delegate<void(ObjectHandle)>&& onPicked) noexcept {
    if (onPicked_.IsBound()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (selected.IsEmpty() || !onPicked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = selected_.TryAppend(selected); !copied) {
        return copied;
    }

    onPicked_ = Move(onPicked);
    if (types_ == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The Attach To picker has no type registry; every row shows the Actor icon");
    }

    return InitializePicker();
}

Result<void> OutlinerActorPicker::Collect(StringView search,
                                          Array<OutlinerPickerEntry>& out) noexcept {
    candidates_.Clear();
    World* world = session_.GetWorld();
    if (world == nullptr) {
        return Result<void>::Success();
    }

    auto collected = OutlinerActions::AttachCandidates(PickerAllocator(), *world, session_.Level(),
                                                       selected_.View(), search, candidates_);
    for (usize index = 0; collected && index < candidates_.Size(); ++index) {
        OutlinerPickerEntry entry(PickerAllocator());
        entry.icon = classIcons_.Find(types_, candidates_[index].type);
        collected = entry.name.TryAssign(candidates_[index].name.View());
        if (collected) {
            collected = out.TryPushBack(Move(entry));
        }
    }

    return collected;
}

void OutlinerActorPicker::OnPicked(usize index) noexcept {
    // 부르는 동안 메뉴가 닫혀 후보가 바뀔 수 있다 — 값을 먼저 꺼낸다.
    const ObjectHandle actor = candidates_[index].actor;
    onPicked_.Execute(actor);
}

} // namespace rocks::editor
