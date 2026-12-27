#include "AnimationBlendGrid.h"

#include "../EditorAnimationLog.h"
#include "AnimationBlendGridIcons.h"
#include "AnimationBlendGridSource.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_blend_grid {

constexpr TextLiteral TrianglesLabel =
    Loc("AnimationBlendEditor.Grid.ShowTriangles", "Show Triangulation");
constexpr TextLiteral TrianglesToolTip =
    Loc("AnimationBlendEditor.Grid.ShowTrianglesToolTip",
        "Shows the triangles that connect the samples. Playback blends the corners of the triangle "
        "that contains the input.");
constexpr TextLiteral NamesLabel = Loc("AnimationBlendEditor.Grid.ShowNames", "Show Sample Names");
constexpr TextLiteral NamesToolTip =
    Loc("AnimationBlendEditor.Grid.ShowNamesToolTip", "Shows the animation name of each sample.");
constexpr TextLiteral StretchLabel =
    Loc("AnimationBlendEditor.Grid.Stretch", "Stretch Grid to Fit");
constexpr TextLiteral StretchToolTip =
    Loc("AnimationBlendEditor.Grid.StretchToolTip",
        "Stretches the grid to fill the view. When off, the grid is square.");

constexpr TextLiteral SelectHint =
    Loc("AnimationBlendEditor.Grid.SelectHint", "Click a sample to select it",
        {.note = "Status line of the blend grid."});
constexpr TextLiteral PreviewHint =
    Loc("AnimationBlendEditor.Grid.PreviewHint",
        "Hold Ctrl to move the preview point, and Alt to show weight details",
        {.note = "Status line of the blend grid."});
constexpr TextLiteral SampleHint =
    Loc("AnimationBlendEditor.Grid.SampleHint",
        "Drag to move the sample, with Shift to snap to the grid",
        {.note = "Status line of the blend grid while the pointer is over a sample."});
constexpr TextLiteral MoveSampleHint =
    Loc("AnimationBlendEditor.Grid.MoveSampleHint",
        "Hold Shift to snap to the grid. Press Esc to cancel",
        {.note = "Status line of the blend grid while a sample is dragged."});
constexpr TextLiteral MovePreviewHint =
    Loc("AnimationBlendEditor.Grid.MovePreviewHint", "Press Esc to cancel",
        {.note = "Status line of the blend grid while the preview point is dragged."});

constexpr TextLiteral ViewOptionsText =
    Loc("AnimationBlendEditor.Grid.ViewOptions", "View Options",
        {.note = "Menu section with the display options of the blend grid."});

// 보기 설정 하나의 단추와 메뉴 항목이다.
struct OptionRow {
    TextLiteral label;
    TextLiteral toolTip;
    ui::VectorImageKey icon;
    bool AnimationBlendGridOptions::* option;
};

constexpr OptionRow OptionRows[] = {
    {TrianglesLabel, TrianglesToolTip, icons::BlendTriangles,
     &AnimationBlendGridOptions::showsTriangles},
    {NamesLabel, NamesToolTip, icons::BlendNames, &AnimationBlendGridOptions::showsNames},
    {StretchLabel, StretchToolTip, icons::BlendStretch, &AnimationBlendGridOptions::stretches},
};

// 부품 사이의 여백이다(UI 단위).
constexpr float RowGap = 8.0f;
constexpr float StatusPadding = 4.0f;

Text HintText(AnimationBlendGridHint hint) noexcept {
    switch (hint) {
    case AnimationBlendGridHint::None:
        break;
    case AnimationBlendGridHint::Select:
        return Text(SelectHint);
    case AnimationBlendGridHint::Preview:
        return Text(PreviewHint);
    case AnimationBlendGridHint::Sample:
        return Text(SampleHint);
    case AnimationBlendGridHint::MoveSample:
        return Text(MoveSampleHint);
    case AnimationBlendGridHint::MovePreview:
        return Text(MovePreviewHint);
    }

    return Text::FromValue(StringView());
}

} // namespace animation_blend_grid

AnimationBlendGrid::AnimationBlendGrid(Allocator& allocator,
                                       SharedPtr<ui::TextShaper> shaper) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator),
      shaper_(Move(shaper)) {
}

AnimationBlendGrid::~AnimationBlendGrid() noexcept {
    // 화면을 밖에서 쥐고 있어도 사라진 이 위젯을 부르지 않는다.
    if (view_) {
        view_->SetOnStateChanged({});
    }
}

Result<void> AnimationBlendGrid::Initialize(const Args& args) noexcept {
    using namespace animation_blend_grid;
    if (view_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto view = SharedPtr<AnimationBlendGridView>::TryMake(allocator_, allocator_, shaper_);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    if (auto ready = view.Value()->Initialize({.source = args.source, .readOnly = args.readOnly});
        !ready) {
        return ready;
    }

    view_ = view.Value();
    view_->SetOptions(args.options);
    if (args.readOnly) {
        return TryAddSlot(view_, ui::Fill(1));
    }

    auto row = MakeToolRow(args.platform);
    auto status =
        ui::MakePlainLabel(allocator_, shaper_, HintText(view_->Hint()), ui::SmallFontSize);
    if (!row || !status) {
        return Result<void>::Failure(!row ? row.Error() : status.Error());
    }

    status_ = status.Value();
    status_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    const SlotArgs slots[] = {
        {.content = row.Value()},
        {.size = ui::Fill(1), .content = view_},
        {.padding = StatusPadding, .align = ui::StackAlignment::Start, .content = status_}};
    if (auto built = Construct({.slots = slots}); !built) {
        return built;
    }

    view_->SetOnStateChanged(ChangedHandler::CreateLambda([this]() noexcept { OnStateChanged(); }));
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>>
AnimationBlendGrid::MakeToolRow(const ui::Platform& platform) noexcept {
    using namespace animation_blend_grid;
    using Made = Result<SharedPtr<ui::Element>>;
    ui::ToolBarBuilder bar(allocator_, shaper_, {}, ui::ToolBarKind::Slim);
    // 그림만 보인다. 글은 접근 이름과 넘침 메뉴에 쓴다.
    bar.SetLabelVisibility(false);
    for (const OptionRow& row : OptionRows) {
        const auto option = row.option;
        bar.AddToggle(
            Text(row.label), row.icon,
            Delegate<bool()>::CreateLambda([this, option]() noexcept { return Options().*option; }),
            Delegate<void(bool)>::CreateLambda(
                [this, option](bool value) noexcept { SetOption(option, value); }),
            Text(row.toolTip), Delegate<bool()>::CreateLambda([this, option]() noexcept {
                return IsOptionVisible(option);
            }));
    }

    auto toolBar = bar.MakeToolBar();
    auto fields = SharedPtr<AnimationBlendGridFields>::TryMake(allocator_, allocator_, shaper_);
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!toolBar || !fields || !row) {
        return Made::Failure(!toolBar ? toolBar.Error() : !fields ? fields.Error() : row.Error());
    }

    auto ready = fields.Value()->Initialize(ui::SmallFontSize, platform);
    if (ready) {
        ready = row.Value()->SetSpacing(RowGap);
    }

    if (ready) {
        const SlotArgs slots[] = {{.content = toolBar.Value()},
                                  {.align = ui::StackAlignment::Center, .content = fields.Value()}};
        ready = row.Value()->Construct({.slots = slots});
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    fields_ = fields.Value();
    return Made::Success(row.Value());
}

void AnimationBlendGrid::SetSource(AnimationBlendGridSource* source) noexcept {
    // 화면은 같은 소스면 아무것도 알리지 않는다. 칸만 접힌 채 남지 않게 한다.
    if (source == view_->Source()) {
        return;
    }

    if (fields_) {
        fields_->Show(nullptr, {});
    }

    view_->SetSource(source);
}

void AnimationBlendGrid::SetOptions(const AnimationBlendGridOptions& options) noexcept {
    view_->SetOptions(options);
}

const AnimationBlendGridOptions& AnimationBlendGrid::Options() const noexcept {
    return view_->Options();
}

void AnimationBlendGrid::SetOnOptionsChanged(ChangedHandler&& handler) noexcept {
    onOptionsChanged_ = Move(handler);
}

void AnimationBlendGrid::SetOnMoveRefused(
    AnimationBlendGridFields::RefusedHandler&& handler) noexcept {
    if (fields_) {
        fields_->SetOnMoveRefused(Move(handler));
    }
}

AnimationBlendGridView& AnimationBlendGrid::View() const noexcept {
    return *view_;
}

AnimationBlendGridFields* AnimationBlendGrid::Fields() const noexcept {
    return fields_.Get();
}

ui::TextLabel* AnimationBlendGrid::StatusLabel() const noexcept {
    return status_.Get();
}

bool AnimationBlendGrid::HasTriangleOption() const noexcept {
    const AnimationBlendGridSource* source = view_->Source();
    return HasStretchOption() && !source->UsesGrid();
}

bool AnimationBlendGrid::HasStretchOption() const noexcept {
    const AnimationBlendGridSource* source = view_->Source();
    return source != nullptr && source->Axes().Size() == AnimationBlendGridAxes;
}

bool AnimationBlendGrid::IsOptionVisible(bool AnimationBlendGridOptions::* option) const noexcept {
    return option == &AnimationBlendGridOptions::showsTriangles ? HasTriangleOption()
           : option == &AnimationBlendGridOptions::stretches    ? HasStretchOption()
                                                                : true;
}

void AnimationBlendGrid::AddViewOptions(ui::MenuBuilder& menu) noexcept {
    using namespace animation_blend_grid;
    menu.BeginSection(Text(ViewOptionsText));
    for (const OptionRow& row : OptionRows) {
        const auto option = row.option;
        if (!IsOptionVisible(option)) {
            continue;
        }

        menu.AddEntry(Text(row.label),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this, option]() noexcept { SetOption(option, !(Options().*option)); }),
                       .isChecked = Delegate<bool()>::CreateLambda(
                           [this, option]() noexcept { return Options().*option; }),
                       .check = ui::MenuCheckKind::Check,
                       .toolTip = Text(row.toolTip)});
    }
}

void AnimationBlendGrid::SetOption(bool AnimationBlendGridOptions::* option, bool value) noexcept {
    AnimationBlendGridOptions options = Options();
    options.*option = value;
    view_->SetOptions(options);
    onOptionsChanged_.ExecuteIfBound();
}

void AnimationBlendGrid::OnStateChanged() noexcept {
    using namespace animation_blend_grid;
    // 화면에서 끄는 동안의 값은 표본 위에 보인다.
    fields_->Show(view_->IsDragging() ? nullptr : view_->Source(), view_->Selected());
    if (auto shown =
            ui::BindPlainLabel(*status_, shaper_, HintText(view_->Hint()), ui::SmallFontSize);
        !shown) {
        Log::Warning(LogEditorAnimation, "The blend grid status could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor
