#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPoseWatchRow.h"

#include "../../EditorAnimationLog.h"
#include "AnimationGraphPoseWatchEye.h"
#include "AnimationGraphPoseWatching.h"
#include "AnimationGraphPoseWatchList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <ToolElements/Filtering/WordHighlight.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_graph_pose_watch_row {

constexpr TextLiteral ColorToolTip =
    Loc("AnimationGraphEditor.PoseWatch.ColorToolTip", "Changes the color of the drawn pose.");
constexpr TextLiteral NotEvaluatedToolTip =
    Loc("AnimationGraphEditor.PoseWatch.NotEvaluated",
        "This pose watch is disabled because it is not being evaluated");
constexpr TextLiteral OtherVersionToolTip =
    Loc("AnimationGraphEditor.PoseWatch.OtherVersion",
        "The character does not play this version of the graph");
constexpr TextLiteral NoTargetToolTip =
    Loc("AnimationGraphEditor.PoseWatch.NoTarget", "No debug target is selected");
constexpr TextLiteral WaitingToolTip =
    Loc("AnimationGraphEditor.PoseWatch.Waiting", "Waiting for the character to update");

constexpr Vec4 EyePadding{2.0f, 2.0f, 2.0f, 2.0f};
constexpr float CellGap = 4.0f;
// 색 칸은 행의 위아래를 이만큼 남긴다.
constexpr float ColorInset = 4.0f;

Text ToolTipOf(AnimationGraphPoseWatchState state) noexcept {
    switch (state) {
    case AnimationGraphPoseWatchState::NoTarget:
        return Text(NoTargetToolTip);

    case AnimationGraphPoseWatchState::OtherVersion:
        return Text(OtherVersionToolTip);

    case AnimationGraphPoseWatchState::Waiting:
        return Text(WaitingToolTip);

    case AnimationGraphPoseWatchState::NotEvaluated:
        return Text(NotEvaluatedToolTip);

    case AnimationGraphPoseWatchState::Captured:
        break;
    }

    return Text();
}

Result<void> PlaceCell(ui::Element& child, const ui::Geometry& row, float x, Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace animation_graph_pose_watch_row

AnimationGraphPoseWatchRow::AnimationGraphPoseWatchRow(Allocator& allocator,
                                                       AnimationGraphPoseWatchList& list) noexcept
    : ui::Element(allocator), allocator_(allocator), list_(list) {
}

AnimationGraphPoseWatchRow::~AnimationGraphPoseWatchRow() noexcept {
    if (eye_) {
        eye_->SetOnClicked({});
    }

    if (color_) {
        color_->SetOnColorCommitted({});
        color_->SetOnClosed({});
    }
}

// --- 칸 만들기 ---

Result<void> AnimationGraphPoseWatchRow::Initialize() noexcept {
    if (eye_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Result<void> built = BuildEye();
    built = built ? BuildColor() : Move(built);
    if (!built) {
        return built;
    }

    auto name = MakeLabel();
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    name_ = Move(name.Value());
    auto graph = MakeLabel();
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    graph_ = Move(graph.Value());
    return built;
}

Result<void> AnimationGraphPoseWatchRow::BuildEye() noexcept {
    using namespace animation_graph_pose_watch_row;
    auto image = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!image || !button) {
        return Result<void>::Failure(!image ? image.Error() : button.Error());
    }

    image.Value()->SetDesiredSize(ui::icons::Icon16);
    Result<void> ready = image.Value()->SetStyleBrush(
        ui::StyleBrush::SvgForeground(AnimationGraphPoseWatchEyeImage(true), ui::icons::Icon16));
    if (ready) {
        ready = button.Value()->Construct({.content = image.Value(),
                                           .style = ui::SimpleButtonStyle(),
                                           .contentPadding = EyePadding,
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           .onClicked = Delegate<void()>::CreateRaw(
                                               this, &AnimationGraphPoseWatchRow::ToggleVisible)});
    }

    ready = ready ? ui::SetTextToolTip(*button.Value(), allocator_, list_.Shaper(),
                                       Text(AnimationGraphPoseWatchEyeToolTip))
                  : Move(ready);
    ready = ready ? TryAddChild(button.Value()) : Move(ready);
    if (ready) {
        eye_ = Move(button.Value());
        eyeImage_ = Move(image.Value());
    }

    return ready;
}

Result<void> AnimationGraphPoseWatchRow::BuildColor() noexcept {
    using namespace animation_graph_pose_watch_row;
    auto color = SharedPtr<ui::ColorPickerButton>::TryMake(allocator_, allocator_, list_.Shaper(),
                                                           list_.PlatformServices());
    if (!color) {
        return Result<void>::Failure(color.Error());
    }

    Result<void> ready = color.Value()->Initialize(ui::NormalFontSize);
    ready = ready
                ? ui::SetTextToolTip(*color.Value(), allocator_, list_.Shaper(), Text(ColorToolTip))
                : Move(ready);
    ready = ready ? TryAddChild(color.Value()) : Move(ready);
    if (ready) {
        color_ = Move(color.Value());
        color_->SetUseAlpha(false);
        // 취소하면 처음 색이 같은 길로 온다.
        color_->SetOnColorCommitted(
            Delegate<void(LinearColor)>::CreateRaw(this, &AnimationGraphPoseWatchRow::HandleColor));
        color_->SetOnClosed(
            Delegate<void()>::CreateRaw(this, &AnimationGraphPoseWatchRow::HandleColorClosed));
    }

    return ready;
}

Result<SharedPtr<ui::TextLabel>> AnimationGraphPoseWatchRow::MakeLabel() noexcept {
    using Made = Result<SharedPtr<ui::TextLabel>>;
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!label) {
        return label;
    }

    Result<void> ready =
        ui::EnableEllipsis(*label.Value(), allocator_, list_.Shaper(), ui::NormalFontSize);
    ready = ready ? TryAddChild(label.Value()) : Move(ready);
    return ready ? Move(label) : Made::Failure(ready.Error());
}

// --- 보이기 ---

Result<void> AnimationGraphPoseWatchRow::Bind(ui::TableItem item) noexcept {
    using namespace animation_graph_pose_watch_row;
    const AnimationGraphPoseWatch* const watch = list_.WatchOf(item.key);
    const AnimationGraphPoseWatchName* const name =
        watch != nullptr ? list_.Watching().Names().Find(watch->node) : nullptr;
    if (!graph_ || name == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    node_ = watch->node;
    Result<void> shown = eyeImage_->SetStyleBrush(ui::StyleBrush::SvgForeground(
        AnimationGraphPoseWatchEyeImage(watch->isVisible), ui::icons::Icon16));
    if (shown && !color_->IsOpen()) {
        colorNode_ = node_;
        shown = color_->SetColor(watch->color);
    }

    shown = shown ? ShowText(*name_, name->name.View()) : Move(shown);
    shown = shown ? ShowText(*graph_, name->graphName.View()) : Move(shown);
    shown = shown ? ShowState(list_.Watching().StateOf(node_)) : Move(shown);
    InvalidateLayout();
    return shown;
}

Result<void> AnimationGraphPoseWatchRow::ShowText(ui::TextLabel& label, StringView text) noexcept {
    // 글이 그대로면 레이블이 다시 셰이핑하지 않는다.
    Result<void> shown =
        label.BindText(Text::FromValue(text), list_.Shaper(), {.size = ui::NormalFontSize});
    return shown ? ui::HighlightWords(label, allocator_, list_.SearchWords()) : Move(shown);
}

Result<void> AnimationGraphPoseWatchRow::ShowState(AnimationGraphPoseWatchState state) noexcept {
    // 곧 올 자세를 기다리는 동안 흐려졌다 밝아지지 않게 한다.
    const bool isShown = state == AnimationGraphPoseWatchState::Captured ||
                         state == AnimationGraphPoseWatchState::Waiting;
    const ui::ColorRef color{isShown ? ui::ColorSource::Foreground
                                     : ui::ColorSource::SubduedForeground};
    name_->SetColor(color);
    graph_->SetColor(color);
    return ui::SetTextToolTip(*this, allocator_, list_.Shaper(),
                              animation_graph_pose_watch_row::ToolTipOf(state));
}

// --- 바꾸기 ---

void AnimationGraphPoseWatchRow::ToggleVisible() noexcept {
    if (const AnimationGraphPoseWatch* const watch = list_.Watching().Watches().Find(node_)) {
        list_.Watching().SetVisible(node_, !watch->isVisible);
    }
}

void AnimationGraphPoseWatchRow::HandleColor(LinearColor color) noexcept {
    list_.Watching().SetColor(colorNode_, color);
}

void AnimationGraphPoseWatchRow::HandleColorClosed() noexcept {
    // 고르는 동안 행이 다른 노드를 받았으면 이제 그 색을 보인다.
    const AnimationGraphPoseWatch* const watch = list_.Watching().Watches().Find(node_);
    if (watch == nullptr) {
        return;
    }

    colorNode_ = node_;
    if (auto shown = color_->SetColor(watch->color); !shown) {
        Log::Warning(LogEditorAnimation, "The color of a pose watch could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void AnimationGraphPoseWatchRow::CloseStaleColor() noexcept {
    if (color_ && color_->IsOpen() && list_.Watching().Watches().Find(colorNode_) == nullptr) {
        color_->Close();
    }
}

// --- 부품과 배치 ---

ui::Button* AnimationGraphPoseWatchRow::Eye() const noexcept {
    return eye_.Get();
}

ui::Frame* AnimationGraphPoseWatchRow::EyeImage() const noexcept {
    return eyeImage_.Get();
}

ui::ColorPickerButton* AnimationGraphPoseWatchRow::Color() const noexcept {
    return color_.Get();
}

ui::TextLabel* AnimationGraphPoseWatchRow::NameLabel() const noexcept {
    return name_.Get();
}

ui::TextLabel* AnimationGraphPoseWatchRow::GraphLabel() const noexcept {
    return graph_.Get();
}

Vec2 AnimationGraphPoseWatchRow::ComputeDesiredSize(float) const noexcept {
    return {0, AnimationGraphPoseWatchRowHeight};
}

Result<void> AnimationGraphPoseWatchRow::Arrange(const ui::Geometry& geometry) noexcept {
    using namespace animation_graph_pose_watch_row;
    SetGeometry(geometry);
    if (!graph_ || list_.Header() == nullptr) {
        return Result<void>::Success();
    }

    const ui::HeaderRow& header = *list_.Header();
    const ui::HeaderColumnLayout eyeColumn =
        header.ColumnLayout(AnimationGraphPoseWatchVisibleColumn);
    const Vec2 eye = eye_->GetDesiredSize();
    Result<void> placed =
        PlaceCell(*eye_, geometry, eyeColumn.x + (eyeColumn.width - eye.x) * 0.5f, eye);
    if (placed) {
        const ui::HeaderColumnLayout column =
            header.ColumnLayout(AnimationGraphPoseWatchColorColumn);
        placed = PlaceCell(*color_, geometry, column.x + CellGap,
                           {math::Max(0.0f, column.width - CellGap * 2.0f),
                            math::Max(0.0f, geometry.size.y - ColorInset * 2.0f)});
    }

    struct Cell {
        ui::TextLabel* label = nullptr;
        usize column = 0;
    };

    const Cell cells[] = {{name_.Get(), AnimationGraphPoseWatchNameColumn},
                          {graph_.Get(), AnimationGraphPoseWatchGraphColumn}};
    for (const Cell& cell : cells) {
        if (placed) {
            const ui::HeaderColumnLayout column = header.ColumnLayout(cell.column);
            const Vec2 wanted = cell.label->GetDesiredSize();
            const float width = math::Max(0.0f, column.width - CellGap * 2.0f);
            placed = PlaceCell(*cell.label, geometry, column.x + CellGap,
                               {math::Min(wanted.x, width), wanted.y});
        }
    }

    return placed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
