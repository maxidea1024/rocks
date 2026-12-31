#include "FoliagePaletteBar.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/FoliageEditorMode.h"
#include "FoliageAssetPicker.h"
#include "FoliagePanelLink.h"
#include "FoliageTypeAdder.h"

#include <Core/Error.h>
#include <Core/Math/Vector4.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <Localization/Loc.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks {

namespace {

constexpr TextLiteral AddName = Loc("Foliage.Palette.Add", "Foliage");
constexpr TextLiteral AddToolTip =
    Loc("Foliage.Palette.Add.ToolTip", "Add a foliage type to the palette");
constexpr TextLiteral CreateHeading = Loc("Foliage.Palette.Add.Create", "Create");
constexpr TextLiteral CreateMeshName =
    Loc("Foliage.Palette.Add.CreateMesh", "New Static Mesh Foliage");
constexpr TextLiteral CreateMeshToolTip =
    Loc("Foliage.Palette.Add.CreateMesh.ToolTip",
        "Create a foliage type that places instances of a static mesh");
constexpr TextLiteral CreateActorName = Loc("Foliage.Palette.Add.CreateActor", "New Actor Foliage");
constexpr TextLiteral CreateActorToolTip =
    Loc("Foliage.Palette.Add.CreateActor.ToolTip", "Create a foliage type that places actors");
constexpr TextLiteral ExistingHeading =
    Loc("Foliage.Palette.Add.Existing", "Add Foliage Type or Static Mesh");

constexpr TextLiteral SearchHint = Loc("Foliage.Palette.Search", "Search Foliage");

constexpr TextLiteral ViewToolTip = Loc("Foliage.Palette.View", "Palette View Options");
constexpr TextLiteral ModeHeading = Loc("Foliage.Palette.View.Mode", "Palette View Mode");
constexpr TextLiteral ThumbnailsName = Loc("Foliage.Palette.View.Thumbnails", "Thumbnails");
constexpr TextLiteral ThumbnailsToolTip =
    Loc("Foliage.Palette.View.Thumbnails.ToolTip", "Display thumbnails for each foliage type");
constexpr TextLiteral ListName = Loc("Foliage.Palette.View.List", "List");
constexpr TextLiteral ListToolTip =
    Loc("Foliage.Palette.View.List.ToolTip", "Display foliage types as a list");
constexpr TextLiteral OptionsHeading = Loc("Foliage.Palette.View.Options", "View Options");
constexpr TextLiteral ToolTipsName = Loc("Foliage.Palette.View.ToolTips", "Show Tooltips");
constexpr TextLiteral ToolTipsToolTip =
    Loc("Foliage.Palette.View.ToolTips.ToolTip",
        "Whether to show tooltips when hovering over foliage types");
constexpr TextLiteral ScaleName = Loc("Foliage.Palette.View.Scale", "Scale");
constexpr TextLiteral ScaleToolTip =
    Loc("Foliage.Palette.View.Scale.ToolTip", "Adjust the size of the thumbnails");
constexpr TextLiteral SelectionHeading = Loc("Foliage.Palette.View.Selection", "Selection");
constexpr TextLiteral ReflectName =
    Loc("Foliage.Palette.View.Reflect", "Reflect Selection in Palette");
constexpr TextLiteral ReflectToolTip =
    Loc("Foliage.Palette.View.Reflect.ToolTip",
        "Select the foliage types of the selected instances in the palette");

constexpr float BarGap = 4.0f;
constexpr Vec2 ViewIconSize{16.0f, 16.0f};
constexpr Vec4 ViewIconPadding{4.0f, 4.0f, 4.0f, 4.0f};
constexpr float ScaleSliderWidth = 120.0f;

} // namespace

FoliagePaletteBar::FoliagePaletteBar(Allocator& allocator, Args&& args) noexcept
    : ui::StackPanel(allocator, ui::StackDirection::Horizontal), allocator_(allocator),
      args_(Move(args)) {
}

FoliagePaletteBar::~FoliagePaletteBar() noexcept {
    if (search_) {
        search_->ResetCallbacks();
    }

    if (add_) {
        add_->DisconnectMenu();
    }

    if (view_) {
        view_->DisconnectMenu();
    }
}

Result<void> FoliagePaletteBar::Initialize() noexcept {
    if (add_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto built = BuildAdd();
    built = built ? BuildSearch() : Move(built);
    built = built ? BuildView() : Move(built);
    if (built) {
        built = SetSpacing(BarGap);
    }

    return built;
}

Result<void> FoliagePaletteBar::BuildAdd() noexcept {
    auto add = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, args_.services.shaper);
    if (!add) {
        return Result<void>::Failure(add.Error());
    }

    auto built = add.Value()->Initialize({.kind = ui::ActionButtonKind::Positive,
                                          .text = Text(AddName),
                                          .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                              this, &FoliagePaletteBar::MakeAddMenu)});
    if (built) {
        built =
            ui::SetTextToolTip(*add.Value(), allocator_, args_.services.shaper, Text(AddToolTip));
    }

    if (built) {
        built = TryAddSlot(add.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        add_ = Move(add.Value());
    }

    return built;
}

Result<void> FoliagePaletteBar::BuildSearch() noexcept {
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, args_.services.shaper, clipboard);
    if (!search) {
        return Result<void>::Failure(search.Error());
    }

    auto built = search.Value()->Initialize(
        {.hint = Text(SearchHint),
         .fontSize = ui::NormalFontSize,
         .onTextChanged = Delegate<void(StringView)>::CreateLambda(
             [this](StringView text) noexcept { args_.onSearch.ExecuteIfBound(text); })});
    if (built) {
        built = TryAddSlot(search.Value(), {.rule = ui::StackSizeRule::Fill,
                                            .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        search_ = Move(search.Value());
    }

    return built;
}

Result<void> FoliagePaletteBar::BuildView() noexcept {
    auto image = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    if (!image || !anchor) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ui::MenuAnchor& view = *anchor.Value();
    image.Value()->SetDesiredSize(ViewIconSize);
    auto built = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Settings, ViewIconSize, ui::ThemeSlot::Foreground));
    built = built ? view.Construct({.content = image.Value()}) : Move(built);
    built = built ? view.SetStyle(ui::SimpleButtonStyle()) : Move(built);
    built = built ? view.SetContentPadding(ViewIconPadding) : Move(built);
    if (built) {
        built = view.SetAccessibility(Text(ViewToolTip), {}, ui::AccessibleBehavior::Custom,
                                      ui::AccessibleBehavior::Auto, false);
    }

    if (built) {
        built = ui::SetTextToolTip(view, allocator_, args_.services.shaper, Text(ViewToolTip));
    }

    if (built) {
        view.SetMenuFactory(
            ui::MenuAnchor::MenuFactory::CreateRaw(this, &FoliagePaletteBar::MakeViewMenu));
        view.SetPlacement(ui::MenuPlacement::BelowRight);
        built = TryAddSlot(anchor.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        view_ = Move(anchor.Value());
    }

    return built;
}

void FoliagePaletteBar::Refresh() noexcept {
    add_->SetEnabled(args_.adder->CanEdit());
}

// --- 더하는 메뉴

Result<SharedPtr<ui::Element>> FoliagePaletteBar::MakeAddMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.services.shaper, *add_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), add_.Get());
    menu.BeginSection(Text(CreateHeading));
    const auto addNew = [&](const TextLiteral& name, const TextLiteral& toolTip,
                            FoliageTypeAdder::NewType kind) noexcept {
        FoliageTypeAdder* const adder = args_.adder.Get();
        menu.AddEntry(
            Text(name),
            {.execute = Delegate<void()>::CreateWeakLambda(
                 args_.adder, [adder, kind]() noexcept { adder->CreateNew(kind); }),
             .canExecute = Delegate<bool()>::CreateWeak(args_.adder, &FoliageTypeAdder::CanCreate),
             .toolTip = Text(toolTip)});
    };
    addNew(CreateMeshName, CreateMeshToolTip, FoliageTypeAdder::NewType::StaticMesh);
    addNew(CreateActorName, CreateActorToolTip, FoliageTypeAdder::NewType::Actor);

    editor::ShellAssetBrowsing* const browsing = args_.services.browsing;
    if (browsing != nullptr && browsing->CanMakeAssetPicker()) {
        const TypeId types[] = {ObjectTypeIdOf<FoliageTypeStaticMesh>(),
                                ObjectTypeIdOf<FoliageTypeActor>(), ObjectTypeIdOf<StaticMesh>()};
        menu.BeginSection(Text(ExistingHeading));
        auto picker = AddFoliageAssetPicker(
            menu, allocator_, *browsing, types, {},
            Delegate<void(AssetId)>::CreateLambda([this](AssetId asset) noexcept {
                add_->Close();
                args_.adder->Add(Span<const AssetId>(&asset, 1));
            }));
        if (!picker) {
            return Made::Failure(picker.Error());
        }
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

// --- 보기 메뉴

FoliagePaletteLook FoliagePaletteBar::Look() const noexcept {
    return args_.link->mode != nullptr ? args_.link->mode->PaletteLook() : FoliagePaletteLook{};
}

template <class Change>
void FoliagePaletteBar::ChangeLook(const Change& change) noexcept {
    if (args_.link->mode != nullptr) {
        FoliagePaletteLook look = Look();
        change(look);
        args_.link->mode->SetPaletteLook(look);
    }
}

Result<SharedPtr<ui::Element>> FoliagePaletteBar::MakeScaleSlider() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto slider = SharedPtr<ui::Slider>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!slider || !box) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    auto built = slider.Value()->SetValue(Look().thumbnailScale);
    if (built) {
        built = ui::SetTextToolTip(*slider.Value(), allocator_, args_.services.shaper,
                                   Text(ScaleToolTip));
    }

    built = built ? box.Value()->SetWidthOverride(ScaleSliderWidth) : Move(built);
    built = built ? box.Value()->TryAddChild(slider.Value()) : Move(built);
    // 목록 보기에는 썸네일이 없다.
    slider.Value()->SetEnabled(!Look().showsList);
    slider.Value()->SetOnChanged(Delegate<void(float)>::CreateLambda([this](float scale) noexcept {
        ChangeLook([scale](FoliagePaletteLook& look) noexcept { look.thumbnailScale = scale; });
    }));
    return built ? Made::Success(box.Value()) : Made::Failure(built.Error());
}

Result<SharedPtr<ui::Element>> FoliagePaletteBar::MakeViewMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.services.shaper, *view_);
    auto slider = MakeScaleSlider();
    if (!context || !slider) {
        return Made::Failure(!context ? context.Error() : slider.Error());
    }

    ui::MenuBuilder menu(context.Value(), view_.Get());
    menu.BeginSection(Text(ModeHeading));
    const auto addMode = [&](const TextLiteral& name, const TextLiteral& toolTip,
                             bool showsList) noexcept {
        menu.AddEntry(Text(name),
                      {.execute = Delegate<void()>::CreateLambda([this, showsList]() noexcept {
                           ChangeLook([showsList](FoliagePaletteLook& look) noexcept {
                               look.showsList = showsList;
                           });
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda(
                           [this, showsList]() noexcept { return Look().showsList == showsList; }),
                       .check = ui::MenuCheckKind::Radio,
                       .toolTip = Text(toolTip)});
    };
    addMode(ThumbnailsName, ThumbnailsToolTip, false);
    addMode(ListName, ListToolTip, true);

    menu.BeginSection(Text(OptionsHeading));
    menu.AddEntry(Text(ToolTipsName), {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                                           ChangeLook([](FoliagePaletteLook& look) noexcept {
                                               look.showsToolTips = !look.showsToolTips;
                                           });
                                       }),
                                       .isChecked = Delegate<bool()>::CreateLambda(
                                           [this]() noexcept { return Look().showsToolTips; }),
                                       .check = ui::MenuCheckKind::Check,
                                       .toolTip = Text(ToolTipsToolTip),
                                       .keepsMenuOpen = true});
    menu.AddWidget(Text(ScaleName), slider.Value());

    menu.BeginSection(Text(SelectionHeading));
    menu.AddEntry(Text(ReflectName),
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       if (args_.link->mode != nullptr) {
                           args_.link->mode->ReflectSelection();
                       }
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept {
                       return args_.link->mode != nullptr &&
                              args_.link->mode->CanReflectSelection();
                   }),
                   .toolTip = Text(ReflectToolTip)});
    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
