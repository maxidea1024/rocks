#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorAnimationLog.h"
#include "AnimationGraphMembersView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Members 탭의 명령과 단축키, 메뉴 부분이다.
namespace rocks::editor {

namespace animation_graph_members_menu {

using Kind = AnimationGraphMemberKind;

constexpr TextLiteral ParameterText =
    Loc("AnimationGraphEditor.Members.Menu.Parameter", "Parameter");
constexpr TextLiteral ParameterToolTip =
    Loc("AnimationGraphEditor.Members.Menu.ParameterToolTip",
        "Adds a value that the game sets and the nodes of this graph read.");
constexpr TextLiteral InputPoseText =
    Loc("AnimationGraphEditor.Members.Menu.InputPose", "Input Pose");
constexpr TextLiteral InputPoseToolTip =
    Loc("AnimationGraphEditor.Members.Menu.InputPoseToolTip",
        "Adds a pose that another animation graph gives when it uses this graph.");
constexpr TextLiteral CreateHeading = Loc("AnimationGraphEditor.Members.Menu.Create", "Add");
constexpr TextLiteral OpenText = Loc("AnimationGraphEditor.Members.Menu.Open", "Open Graph");
constexpr TextLiteral OpenToolTip =
    Loc("AnimationGraphEditor.Members.Menu.OpenToolTip", "Shows this graph.");
constexpr TextLiteral ShowNodeText =
    Loc("AnimationGraphEditor.Members.Menu.ShowNode", "Go to Node");
constexpr TextLiteral ShowNodeToolTip =
    Loc("AnimationGraphEditor.Members.Menu.ShowNodeToolTip", "Shows its node in the graph.");
constexpr TextLiteral FindReferencesText =
    Loc("AnimationGraphEditor.Members.Menu.FindReferences", "Find References");
constexpr TextLiteral FindReferencesToolTip =
    Loc("AnimationGraphEditor.Members.Menu.FindReferencesToolTip",
        "Lists the nodes that read this parameter.");

} // namespace animation_graph_members_menu

const AnimationGraphMember* AnimationGraphMembersView::SelectedMember() const noexcept {
    return started_ ? model_.Find(SelectedKey()) : nullptr;
}

bool AnimationGraphMembersView::CanRename() const noexcept {
    const AnimationGraphMember* const member = SelectedMember();
    return CanEdit() && member != nullptr && member->canRename;
}

bool AnimationGraphMembersView::CanDelete() const noexcept {
    // 주 그래프에는 주인 노드가 없다.
    const AnimationGraphMember* const member = SelectedMember();
    return CanEdit() && member != nullptr &&
           (member->kind == AnimationGraphMemberKind::Parameter || member->place.node != Guid{});
}

bool AnimationGraphMembersView::CanCut() const noexcept {
    return CanCopy() && CanDelete();
}

bool AnimationGraphMembersView::CanCopy() const noexcept {
    const AnimationGraphMember* const member = SelectedMember();
    return member != nullptr && member->kind != AnimationGraphMemberKind::Graph;
}

bool AnimationGraphMembersView::CanDuplicate() const noexcept {
    const AnimationGraphMember* const member = SelectedMember();
    return CanEdit() && member != nullptr && member->kind == AnimationGraphMemberKind::Parameter;
}

void AnimationGraphMembersView::RunRename() noexcept {
    BeginRename(SelectedKey(), CommandUser());
}

void AnimationGraphMembersView::RunDelete() noexcept {
    RequestEdit(RequestKind::Delete, SelectedKey());
}

void AnimationGraphMembersView::RunCut() noexcept {
    RequestEdit(RequestKind::Cut, SelectedKey());
}

void AnimationGraphMembersView::RunCopy() noexcept {
    (void)Copy(SelectedKey());
}

void AnimationGraphMembersView::RunDuplicate() noexcept {
    Duplicate(SelectedKey());
}

Result<void> AnimationGraphMembersView::BuildCommands() noexcept {
    using View = AnimationGraphMembersView;
    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *args_.generic,
                                                    *args_.bindings);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    struct Row {
        Guid id;
        void (View::*run)() noexcept;
        bool (View::*canRun)() const noexcept;
    };
    constexpr Row Rows[] = {{GenericRenameCommand, &View::RunRename, &View::CanRename},
                            {GenericDeleteCommand, &View::RunDelete, &View::CanDelete},
                            {GenericDuplicateCommand, &View::RunDuplicate, &View::CanDuplicate},
                            {GenericCutCommand, &View::RunCut, &View::CanCut},
                            {GenericCopyCommand, &View::RunCopy, &View::CanCopy},
                            {GenericPasteCommand, &View::Paste, &View::CanPaste}};
    for (const Row& row : Rows) {
        if (auto mapped = list.Value()->Map(
                row.id, {.execute = Delegate<void()>::CreateRaw(this, row.run),
                         .canExecute = Delegate<bool()>::CreateRaw(this, row.canRun)});
            !mapped) {
            return mapped;
        }
    }

    commands_ = Move(list.Value());
    return Result<void>::Success();
}

void AnimationGraphMembersView::AddCreateEntries(ui::MenuBuilder& menu) noexcept {
    using namespace animation_graph_members_menu;
    menu.AddEntry(
        Text(ParameterText),
        {.execute =
             Delegate<void()>::CreateLambda([this]() noexcept { AddParameter(CommandUser()); }),
         .canExecute = Delegate<bool()>::CreateRaw(this, &AnimationGraphMembersView::CanEdit),
         .toolTip = Text(ParameterToolTip)});
    menu.AddEntry(
        Text(InputPoseText),
        {.execute =
             Delegate<void()>::CreateLambda([this]() noexcept { AddInputPose(CommandUser()); }),
         .canExecute = Delegate<bool()>::CreateRaw(this, &AnimationGraphMembersView::CanEdit),
         .toolTip = Text(InputPoseToolTip)});
}

Result<SharedPtr<ui::Element>> AnimationGraphMembersView::MakeAddMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *add_, shaper_, *add_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), add_.Get());
    AddCreateEntries(menu);
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

Result<SharedPtr<ui::Element>> AnimationGraphMembersView::MakeContextMenu() noexcept {
    using namespace animation_graph_members_menu;
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *menu_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), menu_.Get());
    const ui::CommandList& commands = *commands_;
    const AnimationGraphMember* const member = model_.Find(menuKey_);
    if (member == nullptr) {
        menu.BeginSection(Text(CreateHeading));
        AddCreateEntries(menu);
        menu.AddSeparator();
        menu.AddCommand(GenericPasteCommand, commands);
    } else {
        if (member->kind == Kind::Parameter) {
            menu.AddEntry(Text(FindReferencesText),
                          {.execute = Delegate<void()>::CreateLambda(
                               [this]() noexcept { FindReferences(menuKey_); }),
                           .toolTip = Text(FindReferencesToolTip)});
        } else {
            const bool isGraph = member->kind == Kind::Graph;
            menu.AddEntry(Text(isGraph ? OpenText : ShowNodeText),
                          {.execute = Delegate<void()>::CreateLambda(
                               [this]() noexcept { Activate(menuKey_, CommandUser()); }),
                           .toolTip = Text(isGraph ? OpenToolTip : ShowNodeToolTip)});
        }

        menu.AddCommand(GenericRenameCommand, commands);
        menu.AddSeparator();
        menu.AddCommand(GenericCutCommand, commands);
        menu.AddCommand(GenericCopyCommand, commands);
        menu.AddCommand(GenericPasteCommand, commands);
        menu.AddCommand(GenericDuplicateCommand, commands);
        menu.AddCommand(GenericDeleteCommand, commands);
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

ui::KeyReply AnimationGraphMembersView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 검색 칸이 쓰지 않은 키로 멤버를 고치지 않는다.
    const ui::Application* const application = ui::Application::Find(*this);
    const bool isSearching = application != nullptr && application->IsFocusWithin(*search_);
    if (!started_ || isSearching || key.input.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    const bool isPlain = !key.chord.control && !key.chord.shift && !key.chord.alt;
    if (key.chord.key == input::Key::Enter && isPlain && !key.input.repeat &&
        SelectedMember() != nullptr) {
        Activate(SelectedKey(), key.user);
        return ui::KeyReply::Handled();
    }

    return commands_->Process(key.chord, key.input.repeat) ? ui::KeyReply::Handled()
                                                           : Element::OnKeyEvent(key);
}

ui::PointerReply AnimationGraphMembersView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!started_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    ui::AffineTransform2D inverse;
    if (event.type == ui::PointerEventType::Up && GetGeometry().render.TryInverse(inverse)) {
        menuKey_ = RowKeyAt(event.position);
        SelectMember(menuKey_);
        if (auto opened =
                menu_->OpenAt(inverse.Apply(event.position), event.userId, ui::FocusCause::Pointer);
            !opened) {
            Log::Warning(LogEditorAnimation,
                         "The animation graph members menu could not be opened ({Error})",
                         ErrorCodeName(opened.Error()));
        }
    }

    return {.handled = true};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
