#include "MaterialFlatToolBar.h"

#include "../EditorMaterialLog.h"
#include "MaterialFlatPreview.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral FlatSizeLabel = Loc("MaterialEditor.FlatPreview.Size", "Preview Size");
constexpr TextLiteral FlatZoomText =
    Loc("MaterialEditor.FlatPreview.Zoom", "Zoom: {Zoom, number, percent}");
constexpr TextLiteral FlatDisplayedText =
    Loc("MaterialEditor.FlatPreview.DisplayedSize", "Currently displayed at: {Width}x{Height}");
constexpr TextLiteral FlatViewLabel = Loc("MaterialEditor.FlatPreview.View", "View");
constexpr TextLiteral FlatViewToolTip =
    Loc("MaterialEditor.FlatPreview.ViewToolTip", "Zoom, background and border options");
constexpr TextLiteral FlatZoomHeading = Loc("MaterialEditor.FlatPreview.ZoomHeading", "Zoom");
constexpr TextLiteral FlatActualLabel =
    Loc("MaterialEditor.FlatPreview.ZoomToActual", "Zoom to 100%");
constexpr TextLiteral FlatActualToolTip = Loc("MaterialEditor.FlatPreview.ZoomToActualToolTip",
                                              "Resets the zoom to 100% and centers the preview.");
constexpr TextLiteral FlatOptionsHeading =
    Loc("MaterialEditor.FlatPreview.OptionsHeading", "Viewport Options");
constexpr TextLiteral FlatBackgroundLabel =
    Loc("MaterialEditor.FlatPreview.Background", "Background");
constexpr TextLiteral FlatBackgroundToolTip =
    Loc("MaterialEditor.FlatPreview.BackgroundToolTip", "Configure the preview's background.");
constexpr TextLiteral FlatSolidLabel = Loc("MaterialEditor.FlatPreview.SolidColor", "Solid Color");
constexpr TextLiteral FlatSolidToolTip =
    Loc("MaterialEditor.FlatPreview.SolidColorToolTip",
        "Displays a solid background color behind the preview.");
constexpr TextLiteral FlatCheckerLabel =
    Loc("MaterialEditor.FlatPreview.Checkerboard", "Checkerboard");
constexpr TextLiteral FlatCheckerToolTip = Loc("MaterialEditor.FlatPreview.CheckerboardToolTip",
                                               "Displays a checkerboard behind the preview.");
constexpr TextLiteral FlatBorderLabel = Loc("MaterialEditor.FlatPreview.ShowBorder", "Show Border");
constexpr TextLiteral FlatBorderToolTip = Loc("MaterialEditor.FlatPreview.ShowBorderToolTip",
                                              "Displays a border around the preview bounds.");
constexpr TextLiteral FlatSettingsLabel = Loc("MaterialEditor.FlatPreview.Settings", "Settings");
constexpr TextLiteral FlatSettingsToolTip = Loc("MaterialEditor.FlatPreview.SettingsToolTip",
                                                "Opens the material editor preferences pane.");

// 크기 칸의 이름이다(가로, 세로).
constexpr TextLiteral FlatAxisLabels[] = {Invariant("X"), Invariant("Y")};
// 크기 칸의 폭(UI 단위)이다(UE MinDesiredValueWidth).
constexpr float FlatSizeBoxWidth = 75.0f;

using FlatRef = WeakPtr<MaterialFlatPreview>;

int32 AxisOf(IntVec2 size, usize axis) noexcept {
    return axis == 0 ? size.x : size.y;
}

Result<SharedPtr<ui::SpinBox>> MakeSizeBox(Allocator& allocator,
                                           const SharedPtr<ui::TextShaper>& shaper,
                                           const FlatRef& owner, usize axis) noexcept {
    const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                .writeClipboardText = &platform::WriteClipboardText};
    auto made = SharedPtr<ui::SpinBox>::TryMake(allocator, allocator, shaper, platform);
    if (!made) {
        return made;
    }

    ui::SpinBox& spin = *made.Value();
    Result<void> ready = spin.Initialize(ui::NormalFontSize);
    if (ready) {
        ready = spin.SetNumericKind(ui::NumericKind::Int32);
    }

    if (ready) {
        ready = spin.SetValueRange(MaterialFlatMinSize, MaterialFlatMaxSize);
    }

    if (ready) {
        ready = spin.SetMinDesiredWidth(FlatSizeBoxWidth);
    }

    if (const SharedPtr<MaterialFlatPreview> shown = owner.Lock(); ready && shown) {
        ready = spin.SetValue(AxisOf(shown->ImageSize(), axis));
    }

    if (!ready) {
        return Result<SharedPtr<ui::SpinBox>>::Failure(ready.Error());
    }

    spin.SetOnChanged(Delegate<void(double)>::CreateLambda([owner, axis](double value) noexcept {
        if (const SharedPtr<MaterialFlatPreview> shown = owner.Lock()) {
            IntVec2 size = shown->ImageSize();
            (axis == 0 ? size.x : size.y) = static_cast<int32>(value);
            shown->SetImageSize(size);
        }
    }));
    return made;
}

// 지금 보이는 크기를 알리는 툴팁이다(열 때 만든다).
Result<SharedPtr<ui::Element>> MakeZoomToolTip(Allocator& allocator,
                                               const SharedPtr<ui::TextShaper>& shaper,
                                               const FlatRef& owner) noexcept {
    const SharedPtr<MaterialFlatPreview> shown = owner.Lock();
    const IntVec2 size = shown ? shown->Layout().DisplayedSize() : IntVec2{};
    auto label = ui::MakePlainLabel(
        allocator, shaper,
        Text::Format(Text(FlatDisplayedText), {{"Width", static_cast<int64>(size.x)},
                                               {"Height", static_cast<int64>(size.y)}}),
        ui::ToolTipFontSize);
    auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator, allocator);
    if (!label || !tip) {
        return Result<SharedPtr<ui::Element>>::Failure(!label ? label.Error() : tip.Error());
    }

    ui::ToolTip::Args args;
    args.text = label.Value();
    if (auto built = tip.Value()->Construct(Move(args)); !built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(tip.Value());
}

Text ZoomTextOf(double zoom) noexcept {
    return Text::Format(Text(FlatZoomText), {{"Zoom", zoom}});
}

void AddBackground(ui::MenuBuilder& menu, const FlatRef& owner, TextLiteral label,
                   TextLiteral toolTip, MaterialPreviewBackground background) noexcept {
    ui::MenuAction action;
    action.check = ui::MenuCheckKind::Radio;
    action.toolTip = Text(toolTip);
    action.execute = Delegate<void()>::CreateLambda([owner, background]() noexcept {
        if (const SharedPtr<MaterialFlatPreview> shown = owner.Lock()) {
            shown->SetBackground(background);
        }
    });
    action.isChecked = Delegate<bool()>::CreateLambda([owner, background]() noexcept {
        const SharedPtr<MaterialFlatPreview> shown = owner.Lock();
        return shown && shown->Look().background == background;
    });
    menu.AddEntry(Text(label), Move(action));
}

} // namespace

Result<void> FillMaterialFlatMenu(ui::MenuBuilder& menu,
                                  const SharedPtr<MaterialFlatPreview>& preview,
                                  bool isContextMenu) noexcept {
    const FlatRef owner(preview);
    menu.BeginSection(Text(FlatZoomHeading));
    ui::MenuAction actual;
    actual.toolTip = Text(FlatActualToolTip);
    actual.execute = Delegate<void()>::CreateLambda([owner]() noexcept {
        if (const SharedPtr<MaterialFlatPreview> shown = owner.Lock()) {
            shown->ZoomToActual();
        }
    });
    actual.canExecute = Delegate<bool()>::CreateLambda([owner]() noexcept {
        const SharedPtr<MaterialFlatPreview> shown = owner.Lock();
        return shown && !shown->Layout().IsReset();
    });
    menu.AddEntry(Text(FlatActualLabel), Move(actual));

    menu.BeginSection(Text(FlatOptionsHeading));
    menu.AddSubMenu(Text(FlatBackgroundLabel),
                    ui::MenuFill::CreateLambda([owner](ui::MenuBuilder& sub) noexcept {
                        AddBackground(sub, owner, FlatSolidLabel, FlatSolidToolTip,
                                      MaterialPreviewBackground::SolidColor);
                        AddBackground(sub, owner, FlatCheckerLabel, FlatCheckerToolTip,
                                      MaterialPreviewBackground::Checkerboard);
                        return Result<void>::Success();
                    }),
                    {.toolTip = Text(FlatBackgroundToolTip)});
    ui::MenuAction border;
    border.check = ui::MenuCheckKind::Check;
    border.toolTip = Text(FlatBorderToolTip);
    border.execute = Delegate<void()>::CreateLambda([owner]() noexcept {
        if (const SharedPtr<MaterialFlatPreview> shown = owner.Lock()) {
            shown->ShowBorder(!shown->Look().showsBorder);
        }
    });
    border.isChecked = Delegate<bool()>::CreateLambda([owner]() noexcept {
        const SharedPtr<MaterialFlatPreview> shown = owner.Lock();
        return shown && shown->Look().showsBorder;
    });
    menu.AddEntry(Text(FlatBorderLabel), Move(border));

    if (!isContextMenu && preview && preview->CanOpenSettings()) {
        menu.AddSeparator();
        ui::MenuAction settings;
        settings.toolTip = Text(FlatSettingsToolTip);
        settings.execute = Delegate<void()>::CreateLambda([owner]() noexcept {
            if (const SharedPtr<MaterialFlatPreview> shown = owner.Lock()) {
                shown->OpenSettings();
            }
        });
        menu.AddEntry(Text(FlatSettingsLabel), Move(settings));
    }

    return Result<void>::Success();
}

Result<void> MaterialFlatToolBar::Build(Allocator& allocator,
                                        const SharedPtr<ui::TextShaper>& shaper,
                                        const WeakPtr<MaterialFlatPreview>& owner) noexcept {
    shaper_ = shaper;
    ui::ToolBarBuilder left(allocator, shaper, {}, ui::ToolBarKind::Slim);
    auto title = ui::ToolBarWidgetFactory::TryCreateLambda(
        allocator, [shaper](Allocator& memory) noexcept -> Result<SharedPtr<ui::Element>> {
            auto label =
                ui::MakePlainLabel(memory, shaper, Text(FlatSizeLabel), ui::NormalFontSize);
            auto cell = SharedPtr<ui::Frame>::TryMake(memory, memory);
            if (!label || !cell) {
                return Result<SharedPtr<ui::Element>>::Failure(!label ? label.Error()
                                                                      : cell.Error());
            }

            // 툴바는 부품에 줄 높이를 다 준다. 글은 숫자 칸과 나란하게 가운데에 놓는다.
            Result<void> built = cell.Value()->SetStyleBrush(ui::StyleBrush::None());
            cell.Value()->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
            if (built) {
                built = cell.Value()->TryAddChild(label.Value());
            }

            return built ? Result<SharedPtr<ui::Element>>::Success(cell.Value())
                         : Result<SharedPtr<ui::Element>>::Failure(built.Error());
        });
    if (!title) {
        return Result<void>::Failure(title.Error());
    }

    left.AddWidget(Text(), Move(title.Value()));
    for (usize axis = 0; axis < 2; ++axis) {
        SharedPtr<ui::SpinBox> box;
        auto made = MakeSizeBox(allocator, shaper, owner, axis);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        // 툴바에는 이 칸을 놓고, 넘침 메뉴에는 열 때마다 새 칸을 놓는다.
        sizes_[axis] = WeakPtr<ui::SpinBox>(made.Value());
        auto factory = ui::ToolBarWidgetFactory::TryCreateLambda(
            allocator,
            [shaper, owner, axis, first = Move(made.Value())](
                Allocator& memory) mutable noexcept -> Result<SharedPtr<ui::Element>> {
                if (first) {
                    return Result<SharedPtr<ui::Element>>::Success(
                        SharedPtr<ui::Element>(Move(first)));
                }

                auto another = MakeSizeBox(memory, shaper, owner, axis);
                return another ? Result<SharedPtr<ui::Element>>::Success(another.Value())
                               : Result<SharedPtr<ui::Element>>::Failure(another.Error());
            });
        if (!factory) {
            return Result<void>::Failure(factory.Error());
        }

        left.AddWidget(Text(FlatAxisLabels[axis]), Move(factory.Value()));
    }

    ui::ToolBarBuilder right(allocator, shaper, {}, ui::ToolBarKind::Slim);
    // 그림만 보인다. 글은 접근 이름과 넘침 메뉴에 쓴다.
    right.SetLabelVisibility(false);
    right.AddComboButton(Text(FlatViewLabel), MaterialFlatViewIcon,
                         ui::MenuFill::CreateLambda([owner](ui::MenuBuilder& menu) noexcept {
                             const SharedPtr<MaterialFlatPreview> shown = owner.Lock();
                             return shown ? FillMaterialFlatMenu(menu, shown, false)
                                          : Result<void>::Success();
                         }),
                         Text(FlatViewToolTip));

    auto size = left.MakeToolBar();
    auto view = right.MakeToolBar();
    auto zoom = ui::MakePlainLabel(allocator, shaper, ZoomTextOf(1.0), ui::NormalFontSize);
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!size || !view || !zoom || !row || !frame) {
        return Result<void>::Failure(!size   ? size.Error()
                                     : !view ? view.Error()
                                     : !zoom ? zoom.Error()
                                     : !row  ? row.Error()
                                             : frame.Error());
    }

    zoom_ = Move(zoom.Value());
    zoom_->SetColor(ui::ColorRef{ui::ColorSource::Foreground});
    Allocator* memory = &allocator;
    Result<void> ready = zoom_->SetToolTipFactory(
        ui::Element::ToolTipFactory::CreateLambda(
            [memory, shaper, owner]() noexcept { return MakeZoomToolTip(*memory, shaper, owner); }),
        Text(FlatZoomHeading));
    if (ready) {
        const ui::StackPanel::SlotArgs slots[] = {
            {.size = ui::Fill(1), .content = size.Value()},
            {.align = ui::StackAlignment::Center, .content = zoom_},
            {.content = view.Value()}};
        ready = row.Value()->Construct({.slots = slots});
    }

    if (ready) {
        // 툴바 사이의 빈 곳도 툴바의 바탕이다.
        ready = frame.Value()->Construct({.content = row.Value()});
    }

    if (ready) {
        ready = frame.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Panel));
    }

    if (ready) {
        root_ = frame.Value();
    }

    return ready;
}

void MaterialFlatToolBar::Update(const MaterialFlatPreview& owner) noexcept {
    for (usize axis = 0; axis < 2; ++axis) {
        const SharedPtr<ui::SpinBox> box = sizes_[axis].Lock();
        const double value = AxisOf(owner.ImageSize(), axis);
        if (box && box->Value() != value && !box->IsEditing() && !box->IsDragging()) {
            if (auto set = box->SetValue(value); !set) {
                Log::Warning(LogEditorMaterial, "The preview size could not be shown ({Error})",
                             ErrorCodeName(set.Error()));
            }
        }
    }

    const double zoom = owner.Layout().Zoom();
    if (zoom != shownZoom_) {
        shownZoom_ = zoom;
        if (auto bound = ui::BindPlainLabel(*zoom_, shaper_, ZoomTextOf(zoom), ui::NormalFontSize);
            !bound) {
            Log::Warning(LogEditorMaterial, "The preview zoom could not be shown ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }

    if (const float opacity = owner.ZoomTextOpacity(); opacity != zoom_->GetRenderOpacity()) {
        (void)zoom_->SetRenderOpacity(opacity);
    }
}

} // namespace rocks::editor
