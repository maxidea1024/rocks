#include "PrefabPivotPicker.h"

#include "../LevelScript/LevelScriptActorName.h"
#include "../Outliner/OutlinerActions.h"

#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <Localization/TextSort.h>
#include <Object/TypeLease.h>
#include <World/World.h>

namespace rocks::editor {

PrefabPivotPicker::PrefabPivotPicker(Allocator& allocator, EditorWorldSource& source,
                                     TypeRegistry* types, SharedPtr<ui::TextShaper> shaper) noexcept
    : OutlinerPicker(allocator, Move(shaper), "Pivot Actor"), source_(source), types_(types),
      candidates_(allocator), classIcons_(allocator) {
}

PrefabPivotPicker::~PrefabPivotPicker() noexcept = default;

Result<void> PrefabPivotPicker::Initialize(Delegate<void(ObjectHandle)>&& onPicked) noexcept {
    if (onPicked_.IsBound()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!onPicked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    onPicked_ = Move(onPicked);
    return InitializePicker();
}

Result<void> PrefabPivotPicker::Collect(StringView search,
                                        Array<OutlinerPickerEntry>& out) noexcept {
    candidates_.Clear();
    World* world = source_.GetWorld();
    if (world == nullptr) {
        return Result<void>::Success();
    }

    Result<void> collected = Result<void>::Success();
    world->ForEachActor([&](ObjectHandle actor) noexcept {
        if (!collected || !OutlinerActions::IsLevelActor(*world, source_.Level(), actor)) {
            return;
        }

        OutlinerAttachCandidate candidate(PickerAllocator());
        candidate.actor = actor;
        collected = ReadActorName(*world, actor, candidate.name);
        if (!collected || (!search.IsEmpty() && !candidate.name.View().Contains(search))) {
            return;
        }

        auto lease = world->Objects().AcquireType(world->Access(), actor);
        if (!lease) {
            collected = Result<void>::Failure(lease.Error());
            return;
        }

        candidate.type = lease.Value().Id();
        collected = candidates_.TryPushBack(Move(candidate));
    });
    if (collected) {
        collected = SortByShownText(
            candidates_.View(), CurrentTextContext(),
            [](const OutlinerAttachCandidate& candidate, ShownTextKey& key) noexcept {
                auto added = key.Append(candidate.name.View());
                // 이름이 같은 Actor의 차례가 열 때마다 바뀌지 않게 한다.
                return added ? key.AppendNumber(candidate.actor.slot) : Move(added);
            });
    }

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

void PrefabPivotPicker::OnPicked(usize index) noexcept {
    // 부르는 동안 메뉴가 닫혀 이 객체가 사라질 수 있다.
    const ObjectHandle actor = candidates_[index].actor;
    onPicked_.Execute(actor);
}

} // namespace rocks::editor
