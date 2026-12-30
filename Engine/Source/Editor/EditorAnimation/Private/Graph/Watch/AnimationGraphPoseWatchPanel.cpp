#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPoseWatchPanel.h"

#include "../../EditorAnimationLog.h"
#include "AnimationGraphPoseWatching.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_graph_pose_watch_panel {

constexpr TextLiteral SearchHint =
    Loc("AnimationGraphEditor.PoseWatch.Search", "Search Pose Watches");
constexpr TextLiteral FollowText =
    Loc("AnimationGraphEditor.PoseWatch.WatchSelectedNodes", "Watch Selected Nodes");
constexpr TextLiteral FollowToolTip =
    Loc("AnimationGraphEditor.PoseWatch.WatchSelectedNodesToolTip",
        "Watches the poses of the selected nodes while they are selected.");

constexpr float PartGap = 4.0f;

} // namespace animation_graph_pose_watch_panel

AnimationGraphPoseWatchPanel::AnimationGraphPoseWatchPanel(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator) {
}

AnimationGraphPoseWatchPanel::~AnimationGraphPoseWatchPanel() noexcept {
    if (follow_) {
        follow_->BindState({});
        follow_->SetOnChanged({});
    }
}

// --- 짓기 ---

Result<void>
AnimationGraphPoseWatchPanel::Initialize(AnimationGraphPoseWatchList::Args&& args) noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.watching || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto list = SharedPtr<AnimationGraphPoseWatchList>::TryMake(allocator_, allocator_);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    watching_ = args.watching;
    list_ = Move(list.Value());
    Result<void> ready = BuildSearch(args);
    ready = ready ? BuildFollowSwitch(args) : Move(ready);
    ready = ready ? list_->Initialize(Move(args)) : Move(ready);
    return ready ? BuildColumn() : Move(ready);
}

Result<void>
AnimationGraphPoseWatchPanel::BuildSearch(const AnimationGraphPoseWatchList::Args& args) noexcept {
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, args.shaper, args.platform);
    if (!search) {
        return Result<void>::Failure(search.Error());
    }

    search_ = Move(search.Value());
    return search_->Initialize(
        {.hint = Text(animation_graph_pose_watch_panel::SearchHint),
         .onTextChanged =
             Delegate<void(StringView)>::CreateLambda([this](StringView text) noexcept {
                 if (auto searched = list_->SetSearchText(text); !searched) {
                     Log::Warning(LogEditorAnimation,
                                  "The pose watch list could not be searched ({Error})",
                                  ErrorCodeName(searched.Error()));
                 }
             })});
}

Result<void> AnimationGraphPoseWatchPanel::BuildFollowSwitch(
    const AnimationGraphPoseWatchList::Args& args) noexcept {
    using namespace animation_graph_pose_watch_panel;
    auto box = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, args.shaper, Text(FollowText), ui::NormalFontSize);
    if (!box || !label) {
        return Result<void>::Failure(!box ? box.Error() : label.Error());
    }

    Result<void> ready = box.Value()->AddLabel(label.Value());
    ready = ready ? ui::SetTextToolTip(*box.Value(), allocator_, args.shaper, Text(FollowToolTip))
                  : Move(ready);
    if (ready) {
        follow_ = Move(box.Value());
        // 다른 창이나 설정 화면에서 바꾼 것도 보인다.
        follow_->BindState(Delegate<ui::CheckState()>::CreateLambda([this]() noexcept {
            return watching_->FollowsSelection() ? ui::CheckState::Checked
                                                 : ui::CheckState::Unchecked;
        }));
        follow_->SetOnChanged(
            Delegate<void(ui::CheckState)>::CreateLambda([this](ui::CheckState state) noexcept {
                watching_->SetFollowsSelection(state == ui::CheckState::Checked);
            }));
    }

    return ready;
}

Result<void> AnimationGraphPoseWatchPanel::BuildColumn() noexcept {
    using namespace animation_graph_pose_watch_panel;
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto top =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!column || !top) {
        return Result<void>::Failure(!column ? column.Error() : top.Error());
    }

    Result<void> ready =
        top.Value()->TryAddSlot(search_, {.rule = ui::StackSizeRule::Fill,
                                          .before = PartGap,
                                          .after = PartGap,
                                          .alignment = ui::StackAlignment::Center});
    ready = ready ? top.Value()->TryAddSlot(
                        follow_, {.after = PartGap, .alignment = ui::StackAlignment::Center})
                  : Move(ready);
    ready = ready ? column.Value()->TryAddSlot(top.Value(), {.before = PartGap, .after = PartGap})
                  : Move(ready);
    ready =
        ready ? column.Value()->TryAddSlot(list_, {.rule = ui::StackSizeRule::Fill}) : Move(ready);
    ready = ready ? TryAddChild(column.Value()) : Move(ready);
    if (ready) {
        column_ = Move(column.Value());
    }

    return ready;
}

// --- 갱신 ---

bool AnimationGraphPoseWatchPanel::NeedsUpdate() const noexcept {
    return column_ && !isReleased_ &&
           (shownWatches_ != watching_->Watches().Revision() ||
            shownNames_ != watching_->Names().Revision() ||
            shownStates_ != watching_->Poses().StateRevision());
}

void AnimationGraphPoseWatchPanel::MarkSeen() noexcept {
    if (list_ && !isReleased_) {
        list_->MarkSeen();
    }
}

void AnimationGraphPoseWatchPanel::Update() noexcept {
    if (!NeedsUpdate()) {
        return;
    }

    shownWatches_ = watching_->Watches().Revision();
    shownNames_ = watching_->Names().Revision();
    shownStates_ = watching_->Poses().StateRevision();
    list_->Sync();
}

void AnimationGraphPoseWatchPanel::Release() noexcept {
    isReleased_ = true;
    if (list_) {
        list_->Release();
    }
}

// --- 부품과 배치 ---

ui::SearchBox* AnimationGraphPoseWatchPanel::Search() const noexcept {
    return search_.Get();
}

ui::CheckBox* AnimationGraphPoseWatchPanel::FollowSwitch() const noexcept {
    return follow_.Get();
}

Vec2 AnimationGraphPoseWatchPanel::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> AnimationGraphPoseWatchPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return column_ ? column_->ArrangeIfNeeded(
                         geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                   : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
