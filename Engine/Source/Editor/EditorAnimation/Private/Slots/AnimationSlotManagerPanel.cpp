#include "AnimationSlotManagerPanel.h"

#include "../EditorAnimationLog.h"
#include "AnimationSlotEditTexts.h"
#include "AnimationSlotTree.h"
#include "AnimationSlotUseList.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

#include <Base/InitializerList.h>

// Slot Manager의 화면 부분이다: 짓기와 놓기, 스켈레톤 따라가기, 찾기, 알림.
namespace rocks::editor {

namespace animation_slot_manager_panel {

constexpr float Gap = 4.0f;
constexpr float HintGap = 8.0f;
// 목록이 열렸을 때 나무와 목록이 나누는 몫이다.
constexpr float TreeShare = 1.0f;
constexpr float UsesShare = 1.0f;
constexpr double NoticeSeconds = 6.0;

constexpr TextLiteral SaveText = Loc("AnimationSlots.Save", "Save");
constexpr TextLiteral SaveToolTip = Loc("AnimationSlots.SaveToolTip", "Saves the skeleton.");
constexpr TextLiteral AddSlotText = Loc("AnimationSlots.AddSlot", "Add Slot");
constexpr TextLiteral AddSlotToolTip =
    Loc("AnimationSlots.AddSlotToolTip", "Adds a slot to the selected slot group.");
constexpr TextLiteral AddGroupText = Loc("AnimationSlots.AddGroup", "Add Group");
constexpr TextLiteral AddGroupToolTip =
    Loc("AnimationSlots.AddGroupToolTip", "Adds a slot group to the skeleton.");
constexpr TextLiteral SearchHint = Loc("AnimationSlots.SearchHint", "Slot name filter...");
constexpr TextLiteral NoSkeletonText =
    Loc("AnimationSlots.NoSkeleton", "Choose a skeleton to manage its slots.",
        {.note = "Shown in the Slot Manager while the asset has no skeleton."});
constexpr TextLiteral UnreadableText =
    Loc("AnimationSlots.Unreadable", "The slots of the skeleton could not be read.");
constexpr TextLiteral ReadOnlyToolTip =
    Loc("AnimationSlots.ReadOnlyToolTip", "The skeleton is read-only.");
constexpr TextLiteral NotChangedText =
    Loc("AnimationSlots.NotChanged", "The slots were not changed");
constexpr TextLiteral LossText =
    Loc("AnimationSlots.Loss", "Slots that are still in use were removed");
constexpr TextLiteral LossDetailText =
    Loc("AnimationSlots.LossDetail",
        "{Count, plural, one {# animation asset uses} other {# animation assets use}} a slot that "
        "the skeleton no longer has.");

void Warn(const Result<void>& done, StringView action) noexcept {
    if (!done) {
        Log::Warning(LogEditorAnimation, "The Slot Manager could not {Action}: {Error}", action,
                     ErrorCodeName(done.Error()));
    }
}

} // namespace animation_slot_manager_panel

AnimationSlotManagerPanel::AnimationSlotManagerPanel(Allocator& allocator,
                                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), edits_(allocator),
      asked_(allocator), question_(allocator) {
}

AnimationSlotManagerPanel::~AnimationSlotManagerPanel() noexcept {
    Stop();
}

// ---- 짓기 ----

Result<void> AnimationSlotManagerPanel::Start(const AnimationSlotManagerArgs& args) noexcept {
    if (isStarted_ || column_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || args.packages == nullptr || args.history == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = args;
    edits_.Start(*args.packages, *args.history);
    isStarted_ = true;
    auto built = BuildLayout();
    built = built ? BuildCommands() : Move(built);
    if (!built) {
        Stop();
        return built;
    }

    shown_ = edits_.Revision();
    ShowHint();
    return built;
}

void AnimationSlotManagerPanel::Stop() noexcept {
    if (!isStarted_) {
        return;
    }

    isStarted_ = false;
    CancelQuestion();
    hook_ = {};
    naming_.Reset();
    blocked_.Reset();
    if (search_) {
        search_->ResetCallbacks();
    }

    if (tree_) {
        tree_->Release();
    }

    if (uses_) {
        uses_->Release();
    }

    edits_.Release();
    args_ = {};
}

Result<void> AnimationSlotManagerPanel::BuildLayout() noexcept {
    using namespace animation_slot_manager_panel;
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, args_.platform);
    auto hint = ui::MakePlainLabel(allocator_, shaper_, Text(NoSkeletonText), ui::NormalFontSize);
    auto tools = MakeToolBar();
    if (!column || !search || !hint || !tools) {
        return Result<void>::Failure(!hint    ? hint.Error()
                                     : !tools ? tools.Error()
                                              : ErrorCode::OutOfMemory);
    }

    search_ = Move(search.Value());
    hint_ = Move(hint.Value());
    hint_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    auto ready = hint_->SetLayoutOptions(0, text::TextAlignment::Left, true);
    ready = ready ? search_->Initialize({.hint = Text(SearchHint),
                                         .onTextChanged = Delegate<void(StringView)>::CreateRaw(
                                             this, &AnimationSlotManagerPanel::Filter)})
                  : Move(ready);
    ready = ready ? BuildTree() : Move(ready);
    ready = ready ? BuildUses() : Move(ready);
    ready = ready ? column.Value()->TryAddSlot(tools.Value(), ui::Auto) : Move(ready);
    ready = ready
                ? column.Value()->TryAddSlot(
                      search_, {.before = Gap, .after = Gap, .crossBefore = Gap, .crossAfter = Gap})
                : Move(ready);
    ready = ready ? column.Value()->TryAddSlot(hint_, {.before = HintGap,
                                                       .after = HintGap,
                                                       .crossBefore = HintGap,
                                                       .crossAfter = HintGap})
                  : Move(ready);
    ready = ready ? column.Value()->TryAddSlot(tree_, ui::Fill(TreeShare)) : Move(ready);
    ready = ready ? column.Value()->TryAddSlot(uses_, ui::Fill(UsesShare)) : Move(ready);
    ready = ready ? TryAddChild(column.Value()) : Move(ready);
    if (ready) {
        column_ = Move(column.Value());
    }

    return ready;
}

Result<void> AnimationSlotManagerPanel::BuildTree() noexcept {
    auto tree = SharedPtr<AnimationSlotTree>::TryMake(allocator_, allocator_, shaper_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    tree_ = Move(tree.Value());
    using Moved = Delegate<void(const AnimationSlotTreeItem&, const AnimationSlotTreeItem&)>;
    return tree_->Initialize(
        {.edits = &edits_,
         .packages = args_.packages,
         .makeMenu =
             ui::MenuAnchor::MenuFactory::CreateRaw(this, &AnimationSlotManagerPanel::MakePopup),
         .onContextMenu =
             Delegate<void(Vec2, uint32)>::CreateRaw(this, &AnimationSlotManagerPanel::OpenMenu),
         .onMoved = Moved::CreateLambda([this](const AnimationSlotTreeItem& slot,
                                               const AnimationSlotTreeItem& group) noexcept {
             Request({.kind = AnimationSlotEditKind::MoveSlot,
                      .place = slot.place,
                      .item = slot.name,
                      .targetPlace = group.place.group,
                      .target = group.name});
         })});
}

Result<void> AnimationSlotManagerPanel::BuildUses() noexcept {
    using Panel = AnimationSlotManagerPanel;
    auto uses = SharedPtr<AnimationSlotUseList>::TryMake(allocator_, allocator_, shaper_);
    if (!uses) {
        return Result<void>::Failure(uses.Error());
    }

    uses_ = Move(uses.Value());
    return uses_->Initialize(
        {.onOpened = Delegate<void(AssetId, TypeId)>::CreateRaw(this, &Panel::OpenAsset),
         .onSaved = Delegate<void()>::CreateRaw(this, &Panel::SaveUsers),
         .onRetried = Delegate<void()>::CreateRaw(this, &Panel::Retry),
         .onClosed = Delegate<void()>::CreateRaw(this, &Panel::CloseUsers)});
}

Result<SharedPtr<ui::Element>> AnimationSlotManagerPanel::MakeToolBar() noexcept {
    using namespace animation_slot_manager_panel;
    using Panel = AnimationSlotManagerPanel;
    ui::ToolBarBuilder bar(allocator_, shaper_, {}, ui::ToolBarKind::Slim);
    // 스켈레톤을 고칠 수 없으면 까닭을 보인다.
    const auto readOnly = [this]() noexcept {
        return Delegate<Text()>::CreateLambda([this]() noexcept {
            return isStarted_ && edits_.HasRead() && !edits_.CanEdit() ? Text(ReadOnlyToolTip)
                                                                       : Text();
        });
    };
    bar.AddButton(Text(SaveText), ui::icons::Save,
                  {.execute = Delegate<void()>::CreateRaw(this, &Panel::Save),
                   .canExecute = Delegate<bool()>::CreateRaw(this, &Panel::CanSave),
                   .toolTip = Text(SaveToolTip)});
    bar.AddSeparator();
    bar.AddButton(Text(AddSlotText), ui::icons::Plus,
                  {.execute = Delegate<void()>::CreateRaw(this, &Panel::AskNewSlot),
                   .canExecute = Delegate<bool()>::CreateRaw(this, &Panel::CanEdit),
                   .toolTip = Text(AddSlotToolTip),
                   .describe = readOnly()});
    bar.AddButton(Text(AddGroupText), ui::icons::Plus,
                  {.execute = Delegate<void()>::CreateRaw(this, &Panel::AskNewGroup),
                   .canExecute = Delegate<bool()>::CreateRaw(this, &Panel::CanEdit),
                   .toolTip = Text(AddGroupToolTip),
                   .describe = readOnly()});
    auto made = bar.MakeToolBar();
    return made ? Result<SharedPtr<ui::Element>>::Success(SharedPtr<ui::Element>(made.Value()))
                : Result<SharedPtr<ui::Element>>::Failure(made.Error());
}

// ---- 스켈레톤 ----

void AnimationSlotManagerPanel::SetSkeleton(ObjectHandle skeleton) noexcept {
    if (!isStarted_ || edits_.Skeleton() == skeleton) {
        return;
    }

    CancelQuestion();
    tree_->Menu()->Close();
    CloseUsers();
    edits_.SetSkeleton(skeleton);
    SyncTree();
}

void AnimationSlotManagerPanel::Update() noexcept {
    if (!isStarted_) {
        return;
    }

    const bool isVisible = ui::Application::Find(*this) != nullptr;
    if (!isVisible) {
        wasVisible_ = false;
        return;
    }

    if (!wasVisible_) {
        wasVisible_ = true;
        edits_.ForgetOutsideChange();
    }

    AskPending();
    SyncTree();
}

bool AnimationSlotManagerPanel::NeedsUpdate() const noexcept {
    return isStarted_ && asked_.waits && ui::Application::Find(*this) != nullptr;
}

void AnimationSlotManagerPanel::SyncTree() noexcept {
    if (!isStarted_) {
        return;
    }

    const uint64 revision = edits_.Revision();
    if (revision == shown_) {
        return;
    }

    // 보이지 못해도 같은 초안을 프레임마다 다시 보이지 않는다.
    shown_ = revision;
    animation_slot_manager_panel::Warn(tree_->Refresh(), "show the slots");
    ShowHint();
    // 화면에 없던 동안의 변경은 보일 때 잊는다.
    if (wasVisible_) {
        NoticeLoss();
    }

    CheckBlocked();
}

void AnimationSlotManagerPanel::ShowHint() noexcept {
    using namespace animation_slot_manager_panel;
    const bool hasRead = edits_.HasRead();
    Warn(ui::BindPlainLabel(*hint_, shaper_,
                            Text(edits_.Skeleton().IsNull() ? NoSkeletonText : UnreadableText),
                            ui::NormalFontSize),
         "show why there are no slots");
    hint_->SetVisibility(hasRead ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    tree_->SetVisibility(hasRead ? ui::Visibility::Visible : ui::Visibility::Collapsed);
}

void AnimationSlotManagerPanel::NoticeLoss() noexcept {
    using namespace animation_slot_manager_panel;
    AnimationSlotUses uses(allocator_);
    const auto lost = edits_.TakeOutsideLoss(uses);
    if (!lost) {
        Warn(Result<void>::Failure(lost.Error()), "check the removed slots");
        return;
    }

    if (lost.Value() && !uses.users.IsEmpty()) {
        Notify(Text(LossText),
               Text::Format(LossDetailText, {{"Count", static_cast<int64>(uses.users.Size())}}),
               true);
    }
}

// ---- 찾기와 고르기 ----

void AnimationSlotManagerPanel::Filter(StringView text) noexcept {
    if (isStarted_) {
        animation_slot_manager_panel::Warn(tree_->SetFilter(text), "find the slots");
    }
}

void AnimationSlotManagerPanel::ShowItem(Name name, bool isGroup) noexcept {
    SyncTree();
    if (!tree_->SelectName(name, isGroup) && tree_->IsFiltered()) {
        animation_slot_manager_panel::Warn(search_->SetText({}), "clear the search");
        Filter({});
        (void)tree_->SelectName(name, isGroup);
    }
}

void AnimationSlotManagerPanel::SelectSlot(Name slot) noexcept {
    if (!isStarted_) {
        return;
    }

    SyncTree();
    // 없는 슬롯 때문에 찾기 칸을 지우지 않는다.
    if (edits_.Draft().FindSlot(slot)) {
        ShowItem(slot, false);
    }
}

void AnimationSlotManagerPanel::SetQuestionHook(QuestionHook&& hook) noexcept {
    hook_ = Move(hook);
}

// ---- 저장과 알림 ----

bool AnimationSlotManagerPanel::CanSaveAsset(AssetId asset) const noexcept {
    return isStarted_ && args_.window != nullptr && args_.window->CanSaveAsset(asset);
}

bool AnimationSlotManagerPanel::CanSave() const noexcept {
    return isStarted_ && edits_.IsDirty() && CanSaveAsset(edits_.SkeletonAsset());
}

void AnimationSlotManagerPanel::Save() noexcept {
    if (CanSave()) {
        // 실패는 창이 알린다.
        (void)args_.window->SaveAsset(edits_.SkeletonAsset());
    }
}

void AnimationSlotManagerPanel::Notify(const Text& title, const Text& detail,
                                       bool isFailure) noexcept {
    if (args_.window == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = title.Clone();
    info.subText = detail.Clone();
    info.expireDuration = animation_slot_manager_panel::NoticeSeconds;
    info.defaultState =
        isFailure ? ui::NotificationCompletionState::Fail : ui::NotificationCompletionState::None;
    args_.window->Notify(Move(info), false);
}

void AnimationSlotManagerPanel::NotifyProblem(ErrorCode error) noexcept {
    Notify(Text(animation_slot_manager_panel::NotChangedText), AnimationSlotEditProblem(error),
           true);
}

// ---- 배치와 키 ----

Vec2 AnimationSlotManagerPanel::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> AnimationSlotManagerPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return column_ ? column_->ArrangeIfNeeded(
                         geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                   : Result<void>::Success();
}

ui::KeyReply AnimationSlotManagerPanel::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 찾기 칸과 목록이 쓰지 않은 키로 슬롯을 고치지 않는다.
    const ui::Application* const application = ui::Application::Find(*this);
    const bool isInTree = application != nullptr && tree_ && application->IsFocusWithin(*tree_);
    if (!isStarted_ || !commands_ || !isInTree ||
        key.input.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    return commands_->Process(key.chord, key.input.repeat) ? ui::KeyReply::Handled()
                                                           : Element::OnKeyEvent(key);
}

} // namespace rocks::editor
