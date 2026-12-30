#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphCurvesPanel.h"

#include "../../EditorAnimationLog.h"
#include "../Preview/AnimationGraphPreview.h"
#include "../Preview/AnimationGraphPreviewCurves.h"
#include "../Watch/AnimationGraphPoseWatching.h"
#include "AnimationGraphCurveFilter.h"
#include "AnimationGraphCurveList.h"
#include "AnimationGraphCurveSourceCombo.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Filtering/FilterBar.h>
#include <ToolElements/Filtering/FilterBarItem.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_graph_curves_panel {

constexpr TextLiteral SearchHint = Loc("AnimationGraphEditor.Curves.Search", "Search Curves");
constexpr TextLiteral ClearText =
    Loc("AnimationGraphEditor.Curves.ClearOverrides", "Clear Overrides");
constexpr TextLiteral ClearToolTip =
    Loc("AnimationGraphEditor.Curves.ClearOverridesToolTip",
        "Return every overridden curve to the weight of the animation");
constexpr TextLiteral FiltersHeading =
    Loc("AnimationGraphEditor.Curves.Filter.Heading", "Curve Filters");
constexpr TextLiteral ActiveText = Loc("AnimationGraphEditor.Curves.Filter.Active", "Active");
constexpr TextLiteral MorphTargetText =
    Loc("AnimationGraphEditor.Curves.Filter.MorphTarget", "Morph Target");
constexpr TextLiteral MaterialText = Loc("AnimationGraphEditor.Curves.Filter.Material", "Material");

constexpr float PartGap = 4.0f;
// 탭이 좁아도 남기는 폭이다.
constexpr float MinimumSearchWidth = 80.0f;
constexpr float MinimumSourceWidth = 60.0f;

void WarnPanel(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorAnimation, "The curve list could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace animation_graph_curves_panel

AnimationGraphCurvesPanel::AnimationGraphCurvesPanel(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator), state_(allocator) {
}

AnimationGraphCurvesPanel::~AnimationGraphCurvesPanel() noexcept {
    // 목록의 행이 놓이며 끌던 값을 되돌릴 수 있어 상태보다 먼저 놓는다.
    if (column_) {
        (void)RemoveChild(*column_);
    }
}

// --- 짓기 ---

Result<void> AnimationGraphCurvesPanel::Initialize(Args&& args) noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> ready = state_.Start({.preview = args.preview,
                                       .watching = args.watching,
                                       .assets = args.assets,
                                       .object = args.object});
    ready = ready ? BuildList(args) : Move(ready);
    ready = ready ? BuildSearch(args) : Move(ready);
    ready = ready ? BuildSource(args) : Move(ready);
    ready = ready ? BuildClearButton(args) : Move(ready);
    ready = ready ? BuildFilters(args) : Move(ready);
    return ready ? BuildColumn() : Move(ready);
}

Result<void> AnimationGraphCurvesPanel::BuildList(const Args& args) noexcept {
    auto list = SharedPtr<AnimationGraphCurveList>::TryMake(allocator_, allocator_, state_,
                                                            args.shaper, args.platform);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    list_ = Move(list.Value());
    return list_->Initialize();
}

Result<void> AnimationGraphCurvesPanel::BuildSearch(const Args& args) noexcept {
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, args.shaper, args.platform);
    if (!search) {
        return Result<void>::Failure(search.Error());
    }

    search_ = Move(search.Value());
    return search_->Initialize(
        {.hint = Text(animation_graph_curves_panel::SearchHint),
         .onTextChanged =
             Delegate<void(StringView)>::CreateLambda([this](StringView text) noexcept {
                 animation_graph_curves_panel::WarnPanel(list_->SetSearchText(text), "be searched");
             })});
}

Result<void> AnimationGraphCurvesPanel::BuildSource(const Args& args) noexcept {
    auto source = SharedPtr<AnimationGraphCurveSourceCombo>::TryMake(allocator_, allocator_, state_,
                                                                     args.watching, args.shaper);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    source_ = Move(source.Value());
    return source_->Initialize();
}

Result<void> AnimationGraphCurvesPanel::BuildClearButton(const Args& args) noexcept {
    using namespace animation_graph_curves_panel;
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, args.shaper);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    clear_ = Move(button.Value());
    Result<void> ready = clear_->Initialize(
        {.text = Text(ClearText), .onClicked = Delegate<void()>::CreateLambda([this]() noexcept {
                                      if (CanClear()) {
                                          state_.Preview()->ReleaseCurves();
                                      }
                                  })});
    ready = ready ? ui::SetTextToolTip(*clear_, allocator_, args.shaper, Text(ClearToolTip))
                  : Move(ready);
    return ready ? clear_->BindEnabled(
                       Delegate<bool()>::CreateRaw(this, &AnimationGraphCurvesPanel::CanClear))
                 : Move(ready);
}

Result<void> AnimationGraphCurvesPanel::BuildFilters(const Args& args) noexcept {
    using namespace animation_graph_curves_panel;
    auto bar = SharedPtr<ui::FilterBar>::TryMake(allocator_, allocator_, args.shaper);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    filters_ = Move(bar.Value());
    // AnimationGraphCurveFilter의 차례다.
    const ui::FilterBarItem items[] = {
        {.name = Text(ActiveText),
         .category = Text(FiltersHeading),
         .color = ui::ThemeSlot::AccentGreen},
        {.name = Text(MorphTargetText),
         .category = Text(FiltersHeading),
         .color = ui::ThemeSlot::AccentBlue},
        {.name = Text(MaterialText),
         .category = Text(FiltersHeading),
         .color = ui::ThemeSlot::AccentPurple},
    };
    static_assert(sizeof(items) / sizeof(items[0]) == AnimationGraphCurveFilterCount);
    Result<void> ready = filters_->Construct(
        {.filters = items,
         .onChanged = Delegate<void()>::CreateRaw(this, &AnimationGraphCurvesPanel::ApplyFilters)});
    for (usize index = 0; index < AnimationGraphCurveFilterCount; ++index) {
        // 셋을 처음부터 줄에 꺼내 둔다. 켜진 것은 목록의 처음 상태를 따른다.
        ready = ready ? filters_->AddFilter(
                            index, list_->HasFilter(static_cast<AnimationGraphCurveFilter>(index)))
                      : Move(ready);
    }

    return ready;
}

Result<void> AnimationGraphCurvesPanel::BuildColumn() noexcept {
    using namespace animation_graph_curves_panel;
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto top =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!column || !top) {
        return Result<void>::Failure(!column ? column.Error() : top.Error());
    }

    Result<void> ready =
        top.Value()->TryAddSlot(search_, {.rule = ui::StackSizeRule::FillContent,
                                          .minSize = MinimumSearchWidth,
                                          .before = PartGap,
                                          .after = PartGap,
                                          .alignment = ui::StackAlignment::Center});
    ready = ready ? top.Value()->TryAddSlot(
                        // 넓으면 제 폭이고 좁으면 검색 칸과 함께 줄어든다.
                        source_, {.rule = ui::StackSizeRule::FillContent,
                                  .weight = 0.0f,
                                  .minSize = MinimumSourceWidth,
                                  .after = PartGap,
                                  .alignment = ui::StackAlignment::Center})
                  : Move(ready);
    ready = ready ? top.Value()->TryAddSlot(
                        clear_, {.after = PartGap, .alignment = ui::StackAlignment::Center})
                  : Move(ready);
    ready = ready ? column.Value()->TryAddSlot(top.Value(), {.before = PartGap, .after = PartGap})
                  : Move(ready);
    ready = ready ? column.Value()->TryAddSlot(filters_, {.after = PartGap, .crossBefore = PartGap})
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

bool AnimationGraphCurvesPanel::NeedsUpdate() const noexcept {
    return state_.NeedsUpdate() || source_->NeedsSync();
}

void AnimationGraphCurvesPanel::Update() noexcept {
    if (state_.NeedsUpdate()) {
        state_.Update();
        list_->Sync();
    }

    if (source_->NeedsSync()) {
        source_->Sync();
    }
}

void AnimationGraphCurvesPanel::ShowOutput() noexcept {
    state_.ShowPose({});
}

void AnimationGraphCurvesPanel::DropLostPose() noexcept {
    state_.DropLostPose();
}

void AnimationGraphCurvesPanel::Release() noexcept {
    if (state_.Preview() != nullptr) {
        state_.Stop();
        source_->Release();
        list_->Sync();
    }
}

void AnimationGraphCurvesPanel::ApplyFilters() noexcept {
    for (usize index = 0; index < AnimationGraphCurveFilterCount; ++index) {
        list_->SetFilter(static_cast<AnimationGraphCurveFilter>(index), filters_->IsEnabled(index));
    }
}

bool AnimationGraphCurvesPanel::CanClear() const noexcept {
    return state_.CanRelease() && !state_.Preview()->Curves().IsEmpty();
}

// --- 부품과 배치 ---

AnimationGraphCurveList* AnimationGraphCurvesPanel::List() const noexcept {
    return list_.Get();
}

ui::SearchBox* AnimationGraphCurvesPanel::Search() const noexcept {
    return search_.Get();
}

ui::FilterBar* AnimationGraphCurvesPanel::Filters() const noexcept {
    return filters_.Get();
}

AnimationGraphCurveSourceCombo* AnimationGraphCurvesPanel::Source() const noexcept {
    return source_.Get();
}

ui::ActionButton* AnimationGraphCurvesPanel::ClearButton() const noexcept {
    return clear_.Get();
}

Vec2 AnimationGraphCurvesPanel::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> AnimationGraphCurvesPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return column_ ? column_->ArrangeIfNeeded(
                         geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                   : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
