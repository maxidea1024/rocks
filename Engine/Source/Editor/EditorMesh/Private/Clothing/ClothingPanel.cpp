#include "ClothingPanel.h"

#include "../EditorMeshLog.h"
#include "ClothAddMenu.h"
#include "ClothDataList.h"
#include "ClothDeformerSettings.h"
#include "ClothMaskList.h"
#include "ClothingState.h"
#include "Paint/ClothPaintMode.h"
#include "Paint/ClothPaintPanel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Layout/Switcher.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ClothingDataText = Loc("MeshEditor.Clothing.Data", "Clothing Data");
constexpr TextLiteral ClothingMasksText = Loc("MeshEditor.Clothing.Masks", "Masks");
constexpr TextLiteral ClothingDeformerText =
    Loc("MeshEditor.Clothing.Deformer", "Mesh Proxy Deformer");
constexpr TextLiteral ClothingAddMaskText = Loc("MeshEditor.Clothing.Masks.Add", "Add a Mask");
constexpr TextLiteral ClothingLodText = Loc("MeshEditor.Clothing.Lod", "LOD{ClothLod}");
constexpr TextLiteral ClothingSelectLodText =
    Loc("MeshEditor.Clothing.SelectLod", "Select LOD{ClothLod}");
constexpr TextLiteral ClothingNoSelectionText =
    Loc("MeshEditor.Clothing.NoSelection", "Select clothing data to edit its settings.");

// 탭 여백이다(UE SClothPaintTab 4).
constexpr float ClothingPanelInset = 4.0f;
constexpr float ClothingAreaGap = 1.0f;
// 영역 본문의 여백이다(UE SClothAssetSelector의 SExpandableArea Padding (0, 2)).
constexpr Vec4 ClothingAreaBodyPadding{0, 2, 0, 2};
constexpr Vec2 ClothingAddIconSize{16, 16};
// DetailsSwitcher의 자식 차례다.
constexpr usize ClothingHintPage = 0;
constexpr usize ClothingDetailsPage = 1;

} // namespace

ClothingPanel::ClothingPanel(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

ClothingPanel::~ClothingPanel() noexcept {
    Disconnect();
    if (lodCombo_) {
        lodCombo_->DisconnectMenu();
    }
}

void ClothingPanel::Disconnect() noexcept {
    if (state_) {
        state_->SetOnChanged({});
    }

    if (paint_ != nullptr) {
        paint_->SetOnChanged({});
        paint_ = nullptr;
    }

    if (paintPanel_) {
        paintPanel_->Release();
    }

    if (addMenu_) {
        addMenu_->Release();
    }

    makePaint_ = {};
    onSynced_ = {};
}

Result<void> ClothingPanel::Initialize(Args&& args) noexcept {
    if (splitter_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.state || !args.shaper || !args.details) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    state_ = Move(args.state);
    shaper_ = Move(args.shaper);
    platform_ = args.platform;
    commands_ = args.commands;
    onSynced_ = Move(args.onSynced);
    paint_ = args.paint;
    makePaint_ = Move(args.makePaint);
    auto addMenu = UniquePtr<ClothAddMenu>::TryMake(
        allocator_, allocator_,
        ClothAddMenu::Args{
            .state = state_, .shaper = shaper_, .assets = args.assets, .browsing = args.browsing});
    if (!addMenu) {
        return Result<void>::Failure(addMenu.Error());
    }

    addMenu_ = Move(addMenu.Value());
    auto areas =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto scroll = SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_);
    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    if (!areas || !scroll || !splitter) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = BuildAreas(*areas.Value());
    if (ready) {
        ready = BuildDetails(args.details);
    }

    if (ready) {
        ready = scroll.Value()->Construct({.content = areas.Value()});
    }

    // 목록과 Details는 저마다 스크롤한다. Details는 보이는 행만 만드는 격자라 한 스크롤 상자에 함께
    // 넣지 않는다.
    splitter.Value()->SetOrientation(ui::StackDirection::Vertical);
    if (ready) {
        ready = splitter.Value()->AddSlot(scroll.Value());
    }

    if (ready) {
        ready = splitter.Value()->AddSlot(detailsSwitcher_);
    }

    if (ready) {
        ready = TryAddChild(splitter.Value());
    }

    if (!ready) {
        return ready;
    }

    splitter_ = splitter.Value();
    state_->SetOnChanged(Delegate<void()>::CreateRaw(this, &ClothingPanel::Sync));
    if (paint_ != nullptr) {
        paint_->SetOnChanged(Delegate<void()>::CreateRaw(this, &ClothingPanel::SyncPaint));
    }

    Sync();
    return Result<void>::Success();
}

Result<void> ClothingPanel::BuildAreas(ui::StackPanel& areas) noexcept {
    const auto listArgs = [this]() noexcept {
        return ClothList::Args{
            .state = state_, .shaper = shaper_, .platform = platform_, .commands = commands_};
    };
    auto dataList = SharedPtr<ClothDataList>::TryMake(allocator_, allocator_, listArgs());
    auto maskList = SharedPtr<ClothMaskList>::TryMake(allocator_, allocator_, listArgs());
    auto deformer = SharedPtr<ClothDeformerSettings>::TryMake(allocator_, allocator_, state_);
    if (!dataList || !maskList || !deformer) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    dataList_ = dataList.Value();
    maskList_ = maskList.Value();
    deformer_ = deformer.Value();
    auto ready = dataList_->Initialize();
    if (ready) {
        ready = maskList_->Initialize();
    }

    if (ready) {
        ready = deformer_->Initialize(shaper_, platform_);
    }

    if (ready) {
        ready = BuildAddMaskButton();
    }

    if (!ready) {
        return ready;
    }

    auto dataControls = BuildDataControls();
    if (!dataControls) {
        return Result<void>::Failure(dataControls.Error());
    }

    auto dataArea = MakeArea(Text(ClothingDataText), dataControls.Value(), dataList_);
    auto maskArea = MakeArea(Text(ClothingMasksText), addMask_, maskList_);
    auto deformerArea = MakeArea(Text(ClothingDeformerText), {}, deformer_);
    if (!dataArea || !maskArea || !deformerArea) {
        return Result<void>::Failure(!dataArea   ? dataArea.Error()
                                     : !maskArea ? maskArea.Error()
                                                 : deformerArea.Error());
    }

    maskArea_ = maskArea.Value();
    deformerArea_ = deformerArea.Value();
    ready = areas.TryAddSlot(dataArea.Value(), {.after = ClothingAreaGap});
    if (ready) {
        ready = areas.TryAddSlot(maskArea_, {.after = ClothingAreaGap});
    }

    if (!ready) {
        return ready;
    }

    return areas.TryAddSlot(deformerArea_, {.after = ClothingAreaGap});
}

Result<SharedPtr<ui::ExpandableArea>>
ClothingPanel::MakeArea(const Text& title, const SharedPtr<ui::Element>& control,
                        const SharedPtr<ui::Element>& body) noexcept {
    using AreaResult = Result<SharedPtr<ui::ExpandableArea>>;
    auto area = SharedPtr<ui::ExpandableArea>::TryMake(allocator_, allocator_, shaper_);
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto label = ui::MakeStyledLabel(allocator_, shaper_, title,
                                     {.typeface = ui::Typeface::Bold, .size = ui::SmallFontSize});
    if (!area || !line || !label) {
        return AreaResult::Failure(!area ? area.Error() : !line ? line.Error() : label.Error());
    }

    label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto ready = line.Value()->TryAddSlot(
        label.Value(), {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
    if (ready && control) {
        ready = line.Value()->TryAddSlot(
            control, {.after = ClothingPanelInset, .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ui::ExpandableAreaStyle style = ui::DefaultExpandableAreaStyle();
        style.bodyPadding = ClothingAreaBodyPadding;
        ready = area.Value()->SetStyle(style);
    }

    // 영역 바탕은 Details 범주 머리와 같다(UE "DetailsView.CategoryTop").
    if (ready) {
        ready = area.Value()->Initialize({.header = line.Value(),
                                          .body = body,
                                          .border = ui::StyleBrush::Color(ui::ThemeSlot::Header)});
    }

    return ready ? AreaResult::Success(area.Value()) : AreaResult::Failure(ready.Error());
}

Result<SharedPtr<ui::Element>> ClothingPanel::BuildDataControls() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto add = addMenu_->MakeButton(*this);
    if (!line || !add) {
        return ElementResult::Failure(!line ? line.Error() : add.Error());
    }

    auto ready = BuildLodCombo();
    if (ready) {
        ready = line.Value()->TryAddSlot(
            add.Value(), {.after = ClothingPanelInset, .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = line.Value()->TryAddSlot(lodCombo_, {.alignment = ui::StackAlignment::Center});
    }

    return ready ? ElementResult::Success(line.Value()) : ElementResult::Failure(ready.Error());
}

Result<void> ClothingPanel::BuildLodCombo() noexcept {
    auto label = ui::MakePlainLabel(allocator_, shaper_, ClothingLodText.Format({{"ClothLod", 0u}}),
                                    ui::NormalFontSize);
    auto combo = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    if (!label || !combo) {
        return Result<void>::Failure(!label ? label.Error() : combo.Error());
    }

    lodText_ = label.Value();
    lodCombo_ = combo.Value();
    return lodCombo_->Construct({.content = lodText_,
                                 .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
                                     [this]() noexcept { return MakeLodMenu(); })});
}

Result<SharedPtr<ui::Element>> ClothingPanel::MakeLodMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const ClothSnapshot::Cloth* cloth = state_->SelectedCloth();
    if (cloth == nullptr) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *lodCombo_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), lodCombo_.Get());
    for (uint32 lod = 0; lod < cloth->lods.Size(); ++lod) {
        menu.AddEntry(ClothingLodText.Format({{"ClothLod", lod}}),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this, lod, generation = state_->Generation()]() noexcept {
                               // 메뉴를 연 뒤 천이 바뀌었으면 번호가 다른 LOD일 수 있다.
                               if (generation == state_->Generation()) {
                                   state_->SelectLod(lod);
                               } else {
                                   Log::Warning(LogEditorMesh, "The clothing changed while the LOD "
                                                               "menu was open; the LOD was not "
                                                               "selected");
                               }
                           }),
                       .toolTip = ClothingSelectLodText.Format({{"ClothLod", lod}})});
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

Result<void> ClothingPanel::BuildAddMaskButton() noexcept {
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto image = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!button || !image) {
        return Result<void>::Failure(!button ? button.Error() : image.Error());
    }

    image.Value()->SetDesiredSize(ClothingAddIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto ready = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::PlusCircle, ClothingAddIconSize, ui::ThemeSlot::Foreground));
    if (ready) {
        ready = button.Value()->Construct({.content = image.Value(),
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           .onClicked = Delegate<void()>::CreateLambda(
                                               [this]() noexcept { maskList_->AddMask(); })});
    }

    if (ready) {
        ready = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (ready) {
        ready = button.Value()->SetAccessibility(Text(ClothingAddMaskText), {},
                                                 ui::AccessibleBehavior::Custom,
                                                 ui::AccessibleBehavior::Auto, false);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*button.Value(), allocator_, shaper_, Text(ClothingAddMaskText));
    }

    addMask_ = button.Value();
    return ready;
}

Result<void> ClothingPanel::BuildDetails(const SharedPtr<ui::Element>& details) noexcept {
    auto switcher = SharedPtr<ui::Switcher>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto hint =
        ui::MakePlainLabel(allocator_, shaper_, Text(ClothingNoSelectionText), ui::NormalFontSize);
    if (!switcher || !frame || !hint) {
        return Result<void>::Failure(!switcher ? switcher.Error()
                                     : !frame  ? frame.Error()
                                               : hint.Error());
    }

    hint.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    ui::Brush none;
    none.mode = ui::BrushMode::None;
    const float inset = ui::DefaultStyleMetrics().spacing.xLarge;
    auto ready = frame.Value()->Construct({.content = hint.Value(),
                                           .brush = none,
                                           .padding = Vec4(inset, inset, inset, inset),
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Start});
    if (ready) {
        ready = switcher.Value()->TryAddChild(frame.Value());
    }

    if (ready) {
        ready = switcher.Value()->TryAddChild(details);
    }

    detailsSwitcher_ = switcher.Value();
    return ready;
}

void ClothingPanel::Sync() noexcept {
    const bool selected = state_->SelectedCloth() != nullptr;
    const ui::Visibility shown = selected ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    addMenu_->Sync();
    dataList_->Sync();
    maskList_->Sync();
    deformer_->Sync();
    lodCombo_->SetVisibility(shown);
    maskArea_->SetVisibility(shown);
    deformerArea_->SetVisibility(shown);
    addMask_->SetEnabled(maskList_->CanAddMask());
    auto ready =
        detailsSwitcher_->SetActiveIndex(selected ? ClothingDetailsPage : ClothingHintPage);
    if (ready && state_->SelectedLod() != nullptr) {
        ready = ui::BindPlainLabel(*lodText_, shaper_,
                                   ClothingLodText.Format({{"ClothLod", state_->LodIndex()}}),
                                   ui::NormalFontSize);
    }

    if (!ready) {
        Log::Warning(LogEditorMesh, "The clothing panel could not show its selection: {Error}",
                     ErrorCodeName(ready.Error()));
    }

    SyncPaint();
    onSynced_.ExecuteIfBound();
}

void ClothingPanel::SyncPaint() noexcept {
    if (paint_ == nullptr) {
        return;
    }

    const bool active = paint_->IsActive();
    paintFailed_ = paintFailed_ && active;
    if (active && !paintPanel_ && !paintFailed_ && makePaint_.IsBound()) {
        auto made = makePaint_.Execute();
        auto placed = made ? splitter_->AddSlot(made.Value()) : Result<void>::Failure(made.Error());
        if (placed) {
            paintPanel_ = Move(made.Value());
        } else {
            paintFailed_ = true;
            Log::Warning(LogEditorMesh, "The cloth paint settings could not be made: {Error}",
                         ErrorCodeName(placed.Error()));
        }
    }

    if (paintPanel_) {
        paintPanel_->SetVisibility(active ? ui::Visibility::Visible : ui::Visibility::Collapsed);
        paintPanel_->Sync();
    }
}

Vec2 ClothingPanel::ComputeDesiredSize(float scale) const noexcept {
    const Vec2 content = splitter_ ? splitter_->ComputeDesiredSize(scale) : Vec2{};
    return {content.x + ClothingPanelInset * 2, content.y + ClothingPanelInset * 2};
}

Result<void> ClothingPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!splitter_) {
        return Result<void>::Success();
    }

    const Vec2 size{math::Max(0.0f, geometry.size.x - ClothingPanelInset * 2),
                    math::Max(0.0f, geometry.size.y - ClothingPanelInset * 2)};
    return splitter_->ArrangeIfNeeded(
        geometry.MakeChild(size, {1, 0, 0, 1, ClothingPanelInset, ClothingPanelInset}, {}, {}));
}

ClothAddMenu* ClothingPanel::AddMenu() const noexcept {
    return addMenu_.Get();
}

ClothDataList* ClothingPanel::DataList() const noexcept {
    return dataList_.Get();
}

ClothMaskList* ClothingPanel::MaskList() const noexcept {
    return maskList_.Get();
}

ClothDeformerSettings* ClothingPanel::Deformer() const noexcept {
    return deformer_.Get();
}

ui::ComboButton* ClothingPanel::LodCombo() const noexcept {
    return lodCombo_.Get();
}

ui::Button* ClothingPanel::AddMaskButton() const noexcept {
    return addMask_.Get();
}

ui::ExpandableArea* ClothingPanel::MaskArea() const noexcept {
    return maskArea_.Get();
}

ui::ExpandableArea* ClothingPanel::DeformerArea() const noexcept {
    return deformerArea_.Get();
}

ClothPaintPanel* ClothingPanel::PaintPanel() const noexcept {
    return paintPanel_.Get();
}

ui::Switcher* ClothingPanel::DetailsSwitcher() const noexcept {
    return detailsSwitcher_.Get();
}

} // namespace rocks::editor
