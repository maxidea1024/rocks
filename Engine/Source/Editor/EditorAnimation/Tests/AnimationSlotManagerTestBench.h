#pragma once

#include "../Private/Slots/AnimationSlotDragOperation.h"
#include "../Private/Slots/AnimationSlotManagerPanel.h"
#include "../Private/Slots/AnimationSlotTree.h"
#include "../Private/Slots/AnimationSlotTreeItem.h"
#include "../Private/Slots/AnimationSlotUseList.h"
#include "AnimationEditorShellTestBench.h"
#include "AnimationSlotAssetsTestBench.h"

#include <AnimationTools/AnimationSlotGroupDraft.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextEntryPopup.h>

// 진짜 에셋을 고치는 Slot Manager 탭의 장면이다(Docs/Design/AnimationComposition 13.17절).
namespace rocks::editor::animation_slot_manager_test_support {

using namespace animation_editor_shell_test_support;
using namespace animation_slot_assets_test_support;

struct SlotManagerBench {
    SlotManagerBench() noexcept : shell(screen.allocator), kinds(screen.allocator) {
        screen.size = {600, 800};
        ready = assets.ready && shell.ready && Make();
    }

    ~SlotManagerBench() noexcept {
        if (panel) {
            panel->Stop();
        }
    }

    bool Make() noexcept {
        auto made = SharedPtr<AnimationSlotManagerPanel>::TryMake(
            screen.allocator, screen.allocator, screen.MakeShaper());
        auto madeModals = SharedPtr<RecordingModals>::TryMake(screen.allocator, dialogApp);
        if (!made || !madeModals ||
            !made.Value()->Start({.packages = &assets.Packages(),
                                  .history = &assets.History(),
                                  .window = &window,
                                  .kinds = &kinds,
                                  .shell = &shell.commands,
                                  .platform = BlendWindowBench::Clipboard()})) {
            return false;
        }

        panel = made.Value();
        modals = madeModals.Value();
        panel->SetSkeleton(assets.Asset(SkeletonId));
        return screen.app.SetModalWindowService(modals) &&
               dialogApp.SetModalWindowService(modals) && screen.SetRoot(panel) && Frame();
    }

    // 물음을 대화상자 대신 받는다. 답은 answer로 한다.
    void HookQuestions() noexcept {
        panel->SetQuestionHook(AnimationSlotManagerPanel::QuestionHook::CreateLambda(
            [this](const Text& text, EditorQuestion::Answer&& reply) noexcept {
                ++questions;
                question = text.Clone();
                answer = Move(reply);
            }));
    }

    bool Answer(ui::AppReturnType with) noexcept {
        const EditorQuestion::Answer reply = Move(answer);
        answer = {};
        return reply.ExecuteIfBound(with) && Frame();
    }

    bool Asks(StringView part) const noexcept {
        auto shown = ResolveText(question, TextContextSnapshot::Source());
        return shown && shown.Value().value.View().Contains(part);
    }

    // 창이 프레임마다 하는 일이다.
    bool Frame() noexcept {
        panel->Update();
        return screen.Paint();
    }

    AnimationSlotTree& Tree() const noexcept {
        return *panel->Tree();
    }

    AnimationSlotUseList& Uses() const noexcept {
        return *panel->Uses();
    }

    usize Steps() noexcept {
        return assets.History().UndoCount();
    }

    bool Pick(StringView name, bool isGroup = false) noexcept {
        return Tree().SelectName(assets.N(name), isGroup) && screen.Paint();
    }

    bool IsPicked(StringView name, bool isGroup = false) noexcept {
        const AnimationSlotTreeItem* const item = Tree().Selected();
        return item != nullptr && item->isGroup == isGroup && item->name == assets.N(name);
    }

    // 고른 슬롯을 group번째 그룹으로 옮긴다.
    void MoveTo(uint32 group) noexcept {
        panel->MoveSelected(group, panel->Edits().Draft().Groups()[group].name);
    }

    // 지금 초안에서 slot이 있는 그룹이 group인지다. group이 비면 slot이 없는지다.
    bool IsIn(StringView slot, StringView group) noexcept {
        AnimationSlotEdits& edits = panel->Edits();
        (void)edits.Revision();
        const auto place = edits.Draft().FindSlot(assets.N(slot));
        return place ? edits.Draft().Groups()[place->group].name == assets.N(group)
                     : group.IsEmpty();
    }

    bool Press(input::Key key) noexcept {
        return screen.Key(key) && screen.Key(key, false) && Frame();
    }

    bool FocusTree() noexcept {
        return screen.app.SetFocus(0, *Tree().List()) && screen.Paint();
    }

    static bool Press(ui::ActionButton* button) noexcept {
        return button != nullptr && button->IsEnabled() &&
               button->PerformAccessibleAction(ui::AccessibleAction::Invoke, {});
    }

    ui::TextEntryPopup* NamePopup() const noexcept {
        return ui::ElementCast<ui::TextEntryPopup>(
            Tree().Menu()->IsOpen() ? Tree().Menu()->MenuContent() : nullptr);
    }

    // 열린 이름 칸의 글을 바꾸고 Enter를 누른다.
    bool Type(StringView text) noexcept {
        if (!screen.Paint() || !screen.Key(input::Key::LeftControl) || !screen.Key(input::Key::A) ||
            !screen.Key(input::Key::A, false) || !screen.Key(input::Key::LeftControl, false)) {
            return false;
        }

        for (usize index = 0; index < text.ByteCount(); ++index) {
            if (!screen.app.RouteKey(
                    0, input::InputEvent::Text(static_cast<uint8>(text.Data()[index])))) {
                return false;
            }
        }

        return screen.Paint() && Press(input::Key::Enter);
    }

    // name의 줄에 놓는 끌기다.
    ui::DragEvent EventAt(const SharedPtr<AnimationSlotDragOperation>& drag, StringView name,
                          bool isGroup) noexcept {
        ui::DragEvent event{
            .pointer = {ui::PointerEventType::Move, {}}, .modifiers = {}, .operation = drag};
        ui::ListView& list = *Tree().List();
        for (usize at = 0; at < list.RowCount(); ++at) {
            const uint64 key = list.ItemAtRow(at).key;
            for (uint32 index = 0; index < Tree().RootCount(); ++index) {
                const AnimationSlotTreeItem& row = Tree().Rows()[index];
                if (Tree().RootKey(index) == key && row.isGroup == isGroup &&
                    row.name == assets.N(name)) {
                    const ui::Geometry& shown = list.ChildAt(at)->GetGeometry();
                    event.pointer.position = shown.render.Apply(shown.size * 0.5f);
                    return event;
                }
            }
        }

        CHECK(false);
        return event;
    }

    // name을 끄는 것이다.
    SharedPtr<AnimationSlotDragOperation> Drag(StringView name, uint64 skeleton) noexcept {
        AnimationSlotTreeItem item;
        for (const AnimationSlotTreeItem& row : Tree().Rows()) {
            if (!row.isGroup && row.name == assets.N(name)) {
                item = row;
            }
        }

        auto made = SharedPtr<AnimationSlotDragOperation>::TryMake(
            screen.allocator, screen.MakeShaper(), assets.Asset(skeleton), item);
        return made ? made.Value() : SharedPtr<AnimationSlotDragOperation>();
    }

    // 창이 에셋을 정말로 저장한다.
    void AllowSaving() noexcept {
        window.onSave = Delegate<bool(AssetId)>::CreateLambda([this](AssetId asset) noexcept {
            auto scope = assets.assets.session.BeginWrite();
            return scope &&
                   assets.Packages().Save(asset, scope.Value().Lock(), EditorSaveOptions{});
        });
    }

    // Attack의 트랙이 쓰는 슬롯을 기록 없이 바꾼다. 저장하지 않은 것이 된다.
    bool UseSlot(uint32 track, StringView slot) noexcept {
        return assets.Modify([&](AnimationComposition& composition) noexcept {
            composition.slotTracks[track].slot = assets.N(slot);
            return true;
        }) && assets.Packages().MarkDirty(FixedId(CompositionId));
    }

    SlotAssetsBench assets;
    GridBenchBase screen;
    ui::Application dialogApp{screen.allocator};
    TestShellCommands shell;
    AssetKindRegistry kinds;
    RecordingWindow window{FixedId(CompositionId)};
    SharedPtr<RecordingModals> modals;
    SharedPtr<AnimationSlotManagerPanel> panel;
    int32 questions = 0;
    Text question;
    EditorQuestion::Answer answer;
    bool ready = false;
};

} // namespace rocks::editor::animation_slot_manager_test_support
