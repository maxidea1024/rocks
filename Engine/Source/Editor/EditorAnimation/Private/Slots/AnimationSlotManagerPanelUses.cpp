#include "../AssetName.h"
#include "../EditorAnimationLog.h"
#include "AnimationSlotEditTexts.h"
#include "AnimationSlotManagerPanel.h"
#include "AnimationSlotUseList.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/AssetKindDesc.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Localization/Loc.h>

#include <Base/InitializerList.h>

// Slot Manager의 막힌 편집 부분이다: 쓰는 에셋의 목록, Save Listed, Retry.
namespace rocks::editor {

namespace animation_slot_manager_uses {

constexpr TextLiteral OpenFailedText =
    Loc("AnimationSlots.Uses.OpenFailed", "The asset could not be opened");
constexpr TextLiteral NoEditorText =
    Loc("AnimationSlots.Uses.NoEditor", "This type of asset has no editor.");

// 없애려는 슬롯은 이름을 바꿀 때나 지울 때나 같다. 새 이름의 슬롯을 먼저 더하면 이름 바꾸기는 할
// 수 없지만 목록은 계속 다시 확인할 수 있어야 한다.
AnimationSlotEdit CheckOf(const AnimationSlotEdit& blocked) noexcept {
    AnimationSlotEdit check = blocked;
    if (check.kind == AnimationSlotEditKind::RenameSlot) {
        check.kind = AnimationSlotEditKind::RemoveSlot;
    }

    return check;
}

} // namespace animation_slot_manager_uses

void AnimationSlotManagerPanel::ShowUsers(const AnimationSlotEdit& edit,
                                          const AnimationSlotUses& uses) noexcept {
    Array<AnimationSlotUseList::Row> rows(allocator_);
    auto done = Result<void>::Success();
    bool canSave = false;
    for (const AnimationSlotUse& use : uses.users) {
        String name(allocator_);
        // 이름을 바꾸는 중이면 잠시 읽을 수 없다. 빈 이름으로 보인다.
        (void)ReadAssetName(*args_.packages, use.asset, name, allocator_);
        const AssetKindDesc* const kind =
            args_.kinds != nullptr ? args_.kinds->Find(use.type) : nullptr;
        done = done
                   ? rows.TryPushBack({.asset = use.asset,
                                       .type = use.type,
                                       .name = Text::FromValue(name.View()),
                                       .kind = kind != nullptr ? kind->displayName.Clone() : Text(),
                                       .reason = use.reason})
                   : Move(done);
        canSave =
            canSave || (use.reason == AnimationSlotUseReason::SavedFile && CanSaveAsset(use.asset));
    }

    // 찾은 순서는 정해져 있지 않다. 다시 확인해도 줄이 뒤섞이지 않게 이름으로 늘어놓는다.
    rows.Sort(
        [](const AnimationSlotUseList::Row& left, const AnimationSlotUseList::Row& right) noexcept {
            const int order =
                StringView::CompareBytes(left.name.SourcePattern(), right.name.SourcePattern());
            return order != 0 ? order < 0 : GuidLess(left.asset.value, right.asset.value);
        });
    const AnimationSlotEdit blocked = edit;
    done =
        done ? uses_->Show(AnimationSlotBlockedText(*args_.packages, blocked), Move(rows), canSave)
             : Move(done);
    if (!done) {
        CloseUsers();
        NotifyProblem(done.Error());
        return;
    }

    blocked_ = blocked;
}

bool AnimationSlotManagerPanel::RefreshUsers() noexcept {
    if (!isStarted_ || !blocked_) {
        return false;
    }

    AnimationSlotUses uses(allocator_);
    if (auto checked = edits_.Check(animation_slot_manager_uses::CheckOf(*blocked_), uses);
        !checked) {
        NotifyProblem(checked.Error());
        return false;
    }

    ShowUsers(*blocked_, uses);
    return blocked_.HasValue();
}

void AnimationSlotManagerPanel::CheckBlocked() noexcept {
    if (!blocked_) {
        return;
    }

    AnimationSlotGroupDraft next(allocator_);
    auto applied = next.CopyFrom(edits_.Draft());
    applied = applied ? animation_slot_manager_uses::CheckOf(*blocked_).Apply(next) : Move(applied);
    if (!applied && applied.Error() == ErrorCode::NotFound) {
        CloseUsers();
    }
}

void AnimationSlotManagerPanel::CloseUsers() noexcept {
    blocked_.Reset();
    if (uses_) {
        uses_->Hide();
    }
}

void AnimationSlotManagerPanel::SaveUsers() noexcept {
    // 저장이 목록을 바꿀 수 있다. 먼저 떠 둔다.
    Array<AssetId> assets(allocator_);
    for (const AnimationSlotUseList::Row& row : uses_->Rows()) {
        if (row.reason != AnimationSlotUseReason::SavedFile) {
            continue;
        }

        if (auto kept = assets.TryPushBack(row.asset); !kept) {
            NotifyProblem(kept.Error());
            return;
        }
    }

    for (const AssetId asset : assets) {
        // 실패는 창이 알린다. 같은 까닭으로 오류 창이 이어지지 않게 멈춘다.
        if (CanSaveAsset(asset) && !args_.window->SaveAsset(asset)) {
            break;
        }
    }

    (void)RefreshUsers();
}

void AnimationSlotManagerPanel::Retry() noexcept {
    if (!blocked_) {
        return;
    }

    (void)edits_.Revision();
    const AnimationSlotEdit blocked = *blocked_;
    const bool isReplaced = blocked.kind == AnimationSlotEditKind::RenameSlot &&
                            !(blocked.name == blocked.item) &&
                            edits_.Draft().FindSlot(blocked.name).HasValue();
    if (!isReplaced) {
        Request(blocked);
        return;
    }

    // 안내대로 새 이름의 슬롯을 먼저 더했다. 남은 일은 옛 슬롯을 지우는 것이다.
    if (!RefreshUsers() || !uses_->Rows().IsEmpty()) {
        return;
    }

    Request(animation_slot_manager_uses::CheckOf(blocked));
    if (!blocked_) {
        ShowItem(blocked.name, false);
    }
}

void AnimationSlotManagerPanel::OpenAsset(AssetId asset, TypeId type) noexcept {
    if (!isStarted_) {
        return;
    }

    if (args_.kinds != nullptr && args_.kinds->CanOpen(type)) {
        // 실패는 여는 쪽이 알린다(AssetOpener).
        (void)args_.kinds->Open(type, asset);
        return;
    }

    Log::Warning(LogEditorAnimation, "Nothing can open the asset {Asset} of type {Type}", asset,
                 type);
    Notify(Text(animation_slot_manager_uses::OpenFailedText),
           Text(animation_slot_manager_uses::NoEditorText), true);
}

} // namespace rocks::editor
