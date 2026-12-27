#include "OutlinerView.h"

#include "../LevelScript/LevelScriptOpener.h"
#include "../LevelScript/LevelScriptReferences.h"
#include "OutlinerViewWarnings.h"

#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ClassRef.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <World/LevelScript.h>
#include <World/World.h>

// Outliner 본체의 레벨 스크립트 항목 부분이다(Docs/Design/LevelScript 11.10절): 고름 판정과 문맥
// 메뉴의 "Edit Level Script"와 "Remove Level Script", 고른 Actor를 레벨 스크립트에 넣는 항목.
namespace rocks::editor {

bool OutlinerView::HasSelectedLevelScript() const noexcept {
    if (!tree_) {
        return false;
    }

    for (const uint64 key : tree_->SelectedKeys()) {
        if (model_.IsLevelScript(model_.FindByKey(key))) {
            return true;
        }
    }

    return false;
}

void OutlinerView::DeselectLevelScript() noexcept {
    const uint32 script = tree_ ? model_.FindLevelScript() : OutlinerNoItem;
    if (script == OutlinerNoItem) {
        return;
    }

    syncingSelection_ = true;
    WarnOutlinerFailure(tree_->SetItemSelection(model_.Item(script).key, false),
                        "leave the level script out of the selection");
    syncingSelection_ = false;
    UpdateFooter();
}

bool OutlinerView::IsOnlyLevelScriptSelected() const noexcept {
    return tree_ && tree_->SelectedKeys().Size() == 1 && HasSelectedLevelScript();
}

void OutlinerView::FillLevelScriptSection(ui::MenuBuilder& menu) noexcept {
    if (!IsOnlyLevelScriptSelected()) {
        return;
    }

    OutlinerView* self = this;
    menu.AddEntry(
        Text(OutlinerEditLevelScriptText),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->EditLevelScript(); }),
         .canExecute = Delegate<bool()>::CreateLambda(
             [self]() noexcept { return self->CanEditLevelScript(); }),
         .icon = ui::icons::Edit,
         .toolTip = Text(OutlinerEditLevelScriptToolTipText)});
    menu.AddEntry(Text(OutlinerRemoveLevelScriptText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->RemoveLevelScript(); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return self->CanRemoveLevelScript(); }),
                   .icon = ui::icons::Delete,
                   .toolTip = Text(OutlinerRemoveLevelScriptToolTipText)});
}

bool OutlinerView::CanEditLevelScript() const noexcept {
    return levelScripts_ != nullptr && LevelScriptOpener::CanOpen(menuContext_);
}

void OutlinerView::EditLevelScript() noexcept {
    if (CanEditLevelScript()) {
        levelScripts_->Open(menuContext_, *this);
    }
}

bool OutlinerView::CanRemoveLevelScript() const noexcept {
    const OutlinerEditTarget target = Target();
    // Tryout World와 처리 중인 World는 바꿀 수 없다.
    return target.IsValid() && !target.world->GetLevelScript(target.level).IsNull() &&
           target.world->CheckSetLevelScript(target.level, ClassRef<LevelScript>()).IsOk();
}

void OutlinerView::FillLevelScriptActor(ui::MenuBuilder& menu, ObjectHandle actor) noexcept {
    if (levelScriptReferences_ == nullptr) {
        return;
    }

    // 꺼진 항목의 툴팁은 까닭이다. 메뉴는 열 때마다 새로 채운다.
    const Text reason = LevelScriptReferences::WhyNot(menuContext_, actor);
    const bool enabled = reason.IsEmpty();
    OutlinerView* self = this;
    menu.AddSeparator();
    menu.AddEntry(
        Text(OutlinerAddReferenceText),
        {.execute = Delegate<void()>::CreateLambda([self, actor]() noexcept {
             self->levelScriptReferences_->Add(self->menuContext_, *self, actor);
         }),
         .canExecute = Delegate<bool()>::CreateLambda([enabled]() noexcept { return enabled; }),
         .toolTip = enabled ? Text(OutlinerAddReferenceToolTipText) : reason.Clone()});
    menu.AddSubMenu(
        Text(OutlinerAddEventText),
        ui::MenuFill::CreateLambda([self, actor](ui::MenuBuilder& sub) noexcept {
            return self->FillLevelScriptEvents(sub, actor);
        }),
        {.canExecute = Delegate<bool()>::CreateLambda([enabled]() noexcept { return enabled; }),
         .toolTip = enabled ? Text(OutlinerAddEventToolTipText) : reason.Clone()});
}

Result<void> OutlinerView::FillLevelScriptEvents(ui::MenuBuilder& menu,
                                                 ObjectHandle actor) noexcept {
    Text problem;
    auto listed =
        levelScriptReferences_->ListEvents(menuContext_, actor, levelScriptEvents_, problem);
    if (!listed) {
        return Result<void>::Failure(listed.Error());
    }

    if (!listed.Value()) {
        menu.AddEntry(problem, {.canExecute = Delegate<bool()>::CreateLambda(
                                    []() noexcept { return false; })});
        return Result<void>::Success();
    }

    OutlinerView* self = this;
    StringView owner;
    for (usize index = 0; index < levelScriptEvents_.Size(); ++index) {
        const LevelScriptActorEvent& event = levelScriptEvents_[index];
        if (event.owner.View() != owner) {
            owner = event.owner.View();
            menu.BeginSection(Text::FromValue(owner));
        }

        menu.AddEntry(Text::FromValue(event.name.View()),
                      {.execute = Delegate<void()>::CreateLambda([self, actor, index]() noexcept {
                           self->levelScriptReferences_->Add(
                               self->menuContext_, *self, actor,
                               self->levelScriptEvents_[index].name.View());
                       })});
    }

    return Result<void>::Success();
}

void OutlinerView::RemoveLevelScript() noexcept {
    // 미룬 다시 만들기가 있으면 고른 것이 앞 모델의 것이다.
    FlushRebuild();
    const OutlinerEditTarget target = Target();
    if (!target.IsValid() || !HasSelectedLevelScript()) {
        return;
    }

    CommandHeader header;
    header.document = target.document->Id();
    header.expectedRevision = target.document->Revision();
    WarnOutlinerCommand(
        target.structure->SetLevelScript(header, target.level, ClassRef<LevelScript>()),
        "remove the level script");
}

} // namespace rocks::editor
