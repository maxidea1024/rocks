// 지형 편집 모드의 패널(Docs/Design/Terrain 7.9.6절과 8.9.3절).
#include "TerrainEditorPanel.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainFileLayer.h"
#include "../Import/TerrainLayerFileName.h"
#include "../Mode/TerrainEditMode.h"
#include "../Mode/TerrainEditText.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTable.h"
#include "TerrainFileDialog.h"
#include "TerrainPanelLayout.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Inspector/InspectorView.h>
#include <Localization/Loc.h>
#include <Meta/GeneratedType.h>
#include <PlatformWindow/Clipboard.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SegmentOption.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

// 도구 막대와 설정 사이에 놓이는 것의 여백이다.
constexpr float PanelGap = 4;

constexpr StringView PanelInspectorId("TerrainEditMode");
// 복사한 높이를 내보낼 때 저장 창에 처음 채우는 이름이다.
constexpr StringView PanelRegionFileName("Heightmap.png");
// 칠 layer의 이름 뒤에 붙이는 확장자다.
constexpr StringView PanelRegionLayerExtension(".png");

constexpr TextLiteral PanelTargetTip =
    Loc("TerrainEditor.Panel.Target.ToolTip", "The terrain that the tools edit.");
constexpr TextLiteral PanelUnnamedTerrain =
    Loc("TerrainEditor.Panel.Target.Unnamed", "(unnamed terrain)");

constexpr ui::VectorImageKey PanelToolIcon(TerrainToolKind kind) noexcept {
    switch (kind) {
    case TerrainToolKind::New:
        return ui::VectorImageKey::FromPath("Terrain/New");
    case TerrainToolKind::ImportExport:
        return ui::VectorImageKey::FromPath("Terrain/ImportExport");
    case TerrainToolKind::Select:
        return ui::VectorImageKey::FromPath("Terrain/Select");
    case TerrainToolKind::Add:
        return ui::VectorImageKey::FromPath("Terrain/Add");
    case TerrainToolKind::Delete:
        return ui::VectorImageKey::FromPath("Terrain/Delete");
    case TerrainToolKind::Resize:
        return ui::VectorImageKey::FromPath("Terrain/Resize");
    case TerrainToolKind::Splines:
        return ui::VectorImageKey::FromPath("Terrain/Splines");
    case TerrainToolKind::ScriptBrush:
        return ui::VectorImageKey::FromPath("Terrain/ScriptBrush");
    case TerrainToolKind::Sculpt:
        return ui::VectorImageKey::FromPath("Terrain/Sculpt");
    case TerrainToolKind::Erase:
        return ui::VectorImageKey::FromPath("Terrain/Erase");
    case TerrainToolKind::Smooth:
    case TerrainToolKind::PaintSmooth:
        return ui::VectorImageKey::FromPath("Terrain/Smooth");
    case TerrainToolKind::Flatten:
    case TerrainToolKind::PaintFlatten:
        return ui::VectorImageKey::FromPath("Terrain/Flatten");
    case TerrainToolKind::Ramp:
        return ui::VectorImageKey::FromPath("Terrain/Ramp");
    case TerrainToolKind::Erosion:
        return ui::VectorImageKey::FromPath("Terrain/Erosion");
    case TerrainToolKind::HydroErosion:
        return ui::VectorImageKey::FromPath("Terrain/HydroErosion");
    case TerrainToolKind::Noise:
    case TerrainToolKind::PaintNoise:
        return ui::VectorImageKey::FromPath("Terrain/Noise");
    case TerrainToolKind::Visibility:
        return ui::VectorImageKey::FromPath("Terrain/Visibility");
    case TerrainToolKind::Mirror:
        return ui::VectorImageKey::FromPath("Terrain/Mirror");
    case TerrainToolKind::CopyPaste:
        return ui::VectorImageKey::FromPath("Terrain/CopyPaste");
    case TerrainToolKind::Mask:
    case TerrainToolKind::PaintMask:
        return ui::VectorImageKey::FromPath("Terrain/Mask");
    case TerrainToolKind::Paint:
        return ui::VectorImageKey::FromPath("Terrain/Paint");
    }

    return {};
}

constexpr ui::StackSlot PanelPaddedSlot() noexcept {
    return {.before = PanelGap, .after = PanelGap, .crossBefore = PanelGap, .crossAfter = PanelGap};
}

ui::Visibility PanelShown(bool isShown) noexcept {
    return isShown ? ui::Visibility::Visible : ui::Visibility::Collapsed;
}

} // namespace

TerrainEditorPanel::TerrainEditorPanel(Allocator& allocator,
                                       SharedPtr<ui::TextShaper> shaper) noexcept
    : ui::Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

TerrainEditorPanel::~TerrainEditorPanel() noexcept {
    Release();
}

Result<void> TerrainEditorPanel::Initialize(const Args& args) noexcept {
    if (args.mode == nullptr || args.modes == nullptr || args.formats == nullptr ||
        args.editors == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    mode_ = args.mode;
    auto made = BuildParts(args);
    if (made) {
        made = BuildInspector(args);
    }

    if (made) {
        made = BuildStack();
    }

    if (made) {
        made = args.modes->AddListener(*this);
    }

    if (!made) {
        Release();
        return made;
    }

    modes_ = args.modes;
    Refresh();
    return made;
}

Result<void> TerrainEditorPanel::BuildParts(const Args& args) noexcept {
    auto layout = SharedPtr<TerrainPanelLayout>::TryMake(allocator_, allocator_);
    const auto makeDialog = [&](TerrainFileDialogKind kind) noexcept {
        return SharedPtr<TerrainFileDialog>::TryMake(allocator_, allocator_, *this, shaper_,
                                                     *args.formats, kind);
    };
    auto dialog = makeDialog(TerrainFileDialogKind::Heightmap);
    auto regionDialog = makeDialog(TerrainFileDialogKind::Heightmap);
    auto layerDialog = makeDialog(TerrainFileDialogKind::Layer);
    auto regionLayerDialog = makeDialog(TerrainFileDialogKind::Layer);
    auto notice = SharedPtr<ui::NoticeBox>::TryMake(allocator_, allocator_, shaper_);
    auto description = ui::MakePlainLabel(
        allocator_, shaper_, TerrainToolDescription(mode_->Tool()), ui::NormalFontSize);
    auto targets = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    if (!layout || !dialog || !regionDialog || !layerDialog || !regionLayerDialog || !notice ||
        !description || !targets) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto attached = layout.Value()->Attach(*mode_); !attached) {
        return attached;
    }

    layout_ = layout.Value();
    layout_->SetOnBrowse(Delegate<void()>::CreateRaw(this, &TerrainEditorPanel::Browse));
    dialog_ = dialog.Value();
    dialog_->SetOnPicked(
        TerrainFileDialog::PickedCallback::CreateWeak(layout_, &TerrainPanelLayout::ChooseFile));
    layout_->SetOnBrowseExport(
        Delegate<void()>::CreateRaw(this, &TerrainEditorPanel::BrowseExport));
    dialog_->SetOnSaved(
        TerrainFileDialog::PickedCallback::CreateWeak(layout_, &TerrainPanelLayout::ChooseExport));
    layout_->SetOnBrowseLayer(
        Delegate<void(StringView)>::CreateRaw(this, &TerrainEditorPanel::BrowseLayer));
    layerDialog_ = layerDialog.Value();
    layerDialog_->SetOnPicked(TerrainFileDialog::PickedCallback::CreateWeak(
        layout_, &TerrainPanelLayout::ChooseLayerFile));
    layerDialog_->SetOnSaved(TerrainFileDialog::PickedCallback::CreateWeak(
        layout_, &TerrainPanelLayout::ChooseLayerFile));
    layout_->SetOnBrowseRegion(
        Delegate<void()>::CreateRaw(this, &TerrainEditorPanel::BrowseRegion));
    layout_->SetOnSaveRegion(
        Delegate<void(StringView, const TerrainRegionExport::Item&)>::CreateRaw(
            this, &TerrainEditorPanel::SaveRegion));
    layout_->SetIsSavingRegion(
        Delegate<bool()>::CreateRaw(this, &TerrainEditorPanel::IsSavingRegion));
    regionDialog_ = regionDialog.Value();
    regionDialog_->SetOnPicked(TerrainFileDialog::PickedCallback::CreateWeak(
        layout_, &TerrainPanelLayout::ChooseRegionFile));
    regionDialog_->SetOnSaved(
        TerrainFileDialog::PickedCallback::CreateWeak(layout_, &TerrainPanelLayout::ExportRegion));
    regionLayerDialog_ = regionLayerDialog.Value();
    regionLayerDialog_->SetOnSaved(
        TerrainFileDialog::PickedCallback::CreateWeak(layout_, &TerrainPanelLayout::ExportRegion));
    notice_ = notice.Value();
    description_ = description.Value();
    targets_ = targets.Value();

    auto built = notice_->Initialize({.kind = ui::NoticeKind::Info});
    if (built) {
        built = description_->SetLayoutOptions(0, text::TextAlignment::Left, true);
    }

    if (built) {
        built = targets_->Initialize(
            {.onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
                 [this](int32 index, StringView, ui::SelectionCause cause) noexcept {
                     if (cause != ui::SelectionCause::Direct) {
                         ChooseTarget(index);
                     }
                 }),
             .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([this](usize index) noexcept {
                 return index < choices_.Size() && !choices_[index].label.IsEmpty()
                            ? Text::FromValue(choices_[index].label.View())
                            : Text(PanelUnnamedTerrain);
             })});
    }

    if (built) {
        built = ui::SetTextToolTip(*targets_, allocator_, shaper_, Text(PanelTargetTip));
    }

    if (built) {
        built = BuildPatchNotice();
    }

    if (built) {
        built = BuildScriptBrushNotice();
    }

    if (built) {
        built = BuildToolModes();
    }

    return built ? BuildTools() : Move(built);
}

Result<void> TerrainEditorPanel::BuildPatchNotice() noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto notice = SharedPtr<ui::NoticeBox>::TryMake(allocator_, allocator_, shaper_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto label =
        ui::MakePlainLabel(allocator_, shaper_, TerrainFixPatchesText(), ui::NormalFontSize);
    if (!stack || !notice || !button || !label) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    patches_ = stack.Value();
    patchNotice_ = notice.Value();
    fixPatches_ = button.Value();
    auto built = patchNotice_->Initialize({.kind = ui::NoticeKind::Warning});
    if (built) {
        built =
            fixPatches_->Construct({.content = label.Value(),
                                    .horizontalAlignment = ui::StackAlignment::Center,
                                    .verticalAlignment = ui::StackAlignment::Center,
                                    .onClicked = Delegate<void()>::CreateLambda([this]() noexcept {
                                        if (mode_ != nullptr) {
                                            mode_->FixPatchBindings();
                                            Schedule();
                                        }
                                    })});
    }

    if (built) {
        built = ui::SetTextToolTip(*fixPatches_, allocator_, shaper_, TerrainFixPatchesToolTip());
    }

    if (built) {
        built = patches_->TryAddSlot(patchNotice_, PanelPaddedSlot());
    }

    return built ? patches_->TryAddSlot(fixPatches_, PanelPaddedSlot()) : Move(built);
}

Result<void> TerrainEditorPanel::BuildScriptBrushNotice() noexcept {
    auto notice = SharedPtr<ui::NoticeBox>::TryMake(allocator_, allocator_, shaper_);
    if (!notice) {
        return Result<void>::Failure(notice.Error());
    }

    scriptBrushNotice_ = notice.Value();
    return scriptBrushNotice_->Initialize({.kind = ui::NoticeKind::Warning});
}

Result<void> TerrainEditorPanel::BuildToolModes() noexcept {
    auto control = SharedPtr<ui::SegmentedControl>::TryMake(allocator_, allocator_, shaper_);
    if (!control) {
        return Result<void>::Failure(control.Error());
    }

    ui::SegmentOption options[TerrainToolModeCount];
    for (usize index = 0; index < TerrainToolModeCount; ++index) {
        const TerrainToolMode mode = static_cast<TerrainToolMode>(index);
        options[index].value = index;
        options[index].text = TerrainToolModeName(mode);
        options[index].toolTip = TerrainToolModeDescription(mode);
    }

    if (auto made = control.Value()->Initialize({.options = options}); !made) {
        return made;
    }

    toolModes_ = control.Value();
    toolModes_->SetOnValueChanged(ui::SegmentedControl::ValueHandler::CreateLambda(
        [this](uint64 value) noexcept { ChooseToolMode(static_cast<TerrainToolMode>(value)); }));
    return Result<void>::Success();
}

Result<void> TerrainEditorPanel::BuildTools() noexcept {
    for (usize index = 0; index < TerrainToolModeCount; ++index) {
        ui::ToolBarBuilder builder(allocator_, shaper_, {}, ui::ToolBarKind::Normal);
        for (const TerrainToolKind kind : TerrainToolsOf(static_cast<TerrainToolMode>(index))) {
            AddTool(builder, kind);
        }

        auto tools = builder.MakeToolBar();
        if (!tools) {
            return Result<void>::Failure(tools.Error());
        }

        tools_[index] = Move(tools.Value());
    }

    return Result<void>::Success();
}

void TerrainEditorPanel::AddTool(ui::ToolBarBuilder& builder, TerrainToolKind kind) noexcept {
    builder.AddButton(TerrainToolName(kind), PanelToolIcon(kind),
                      {.execute = Delegate<void()>::CreateLambda([this, kind]() noexcept {
                           if (mode_ != nullptr) {
                               (void)mode_->SetTool(kind);
                           }
                       }),
                       .canExecute = Delegate<bool()>::CreateLambda([this, kind]() noexcept {
                           // New 말고는 대상 지형이 있어야 한다(UE).
                           return mode_ != nullptr && modes_ != nullptr && modes_->CanEdit() &&
                                  (kind == TerrainToolKind::New ||
                                   !(mode_->TerrainGuid() == Guid{}));
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda([this, kind]() noexcept {
                           return mode_ != nullptr && mode_->Tool() == kind;
                       }),
                       .check = ui::MenuCheckKind::Radio},
                      TerrainToolDescription(kind));
}

Result<void> TerrainEditorPanel::BuildInspector(const Args& args) noexcept {
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto view =
        SharedPtr<editor::InspectorView>::TryMake(allocator_, allocator_, shaper_, clipboard);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    inspector_ = view.Value();
    layouts_[0] = {.type = TypeIdOf<TerrainToolSettings>(),
                   .customize = Delegate<Result<void>(editor::InspectorLayoutBuilder&)>::CreateRaw(
                       layout_.Get(), &TerrainPanelLayout::Customize)};
    auto made = inspector_->Initialize(
        {.editors = args.editors,
         .viewId = PanelInspectorId,
         .instanceLayouts = Span<const editor::InspectorInstanceLayout>(layouts_)});
    if (!made) {
        return made;
    }

    inspector_->SetAssetContext(args.assets);
    TerrainToolDocument& settings = mode_->Settings();
    const ObjectHandle object = settings.Settings();
    return inspector_->SetTargets({.document = &settings.Document(),
                                   .commands = &settings.Commands(),
                                   .objects = Span<const ObjectHandle>(&object, 1)});
}

Result<void> TerrainEditorPanel::BuildStack() noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    auto built = stack.Value()->TryAddSlot(notice_, PanelPaddedSlot());
    if (built) {
        built = stack.Value()->TryAddSlot(patches_, {});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(scriptBrushNotice_, PanelPaddedSlot());
    }

    if (built) {
        built = stack.Value()->TryAddSlot(toolModes_, PanelPaddedSlot());
    }

    for (const SharedPtr<ui::ToolBar>& tools : tools_) {
        if (built) {
            built = stack.Value()->TryAddSlot(tools, {});
        }
    }

    if (built) {
        built = stack.Value()->TryAddSlot(description_, PanelPaddedSlot());
    }

    if (built) {
        built = stack.Value()->TryAddSlot(targets_, PanelPaddedSlot());
    }

    if (built) {
        built = stack.Value()->TryAddSlot(inspector_, ui::Fill(1));
    }

    if (built) {
        built = TryAddChild(stack.Value());
    }

    if (built) {
        stack_ = stack.Value();
    }

    return built;
}

void TerrainEditorPanel::Release() noexcept {
    frameTimer_.Reset();
    isPending_ = false;
    if (modes_ != nullptr) {
        modes_->RemoveListener(*this);
        modes_ = nullptr;
    }

    if (layout_) {
        // 하던 끌기를 확정한다. 문서가 아직 살아 있어야 한다.
        layout_->Detach();
    }

    if (inspector_ && mode_ != nullptr) {
        // 모드가 곧 문서를 부순다.
        if (auto released = inspector_->SetTargets({}); !released) {
            inspector_->ForgetDocument();
        }
    }

    mode_ = nullptr;
}

// --- 맞추기

editor::InspectorAssetContext
TerrainEditorPanel::AssetsOf(const editor::PanelContext& context) noexcept {
    return {.assets = context.assets,
            .browsing = context.assetBrowsing,
            .kinds = context.kinds,
            .thumbnails = context.thumbnails};
}

void TerrainEditorPanel::OnUpdateRequested(editor::EditorModeManager& modes) noexcept {
    (void)modes;
    Schedule();
}

void TerrainEditorPanel::OnActiveModeLeaving(editor::EditorModeManager& modes,
                                             editor::EditorMode* mode) noexcept {
    (void)modes;
    (void)mode;
    Release();
    SetEnabled(false);
}

void TerrainEditorPanel::Schedule() noexcept {
    isPending_ = true;
    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    const SharedPtr<ui::Application*> timerApp = frameTimerApp_.Lock();
    if ((frameTimer_ && timerApp && *timerApp == app) || app == nullptr || !self) {
        // 화면에 붙지 않았으면 붙은 뒤의 배치나 FlushPending이 맞춘다.
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { FlushPending(); }));
    if (!timer) {
        Log::Warning(LogTerrainEditor, "The terrain panel could not schedule its update: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    frameTimer_ = Move(timer.Value());
    // 실패하면 다음 Schedule이 타이머를 새로 건다.
    auto context = app->WeakContext();
    frameTimerApp_ = context ? Move(context.Value()) : WeakPtr<ui::Application*>();
}

void TerrainEditorPanel::FlushPending() noexcept {
    // 타이머 콜백 안에서 토큰을 놓아도 된다.
    frameTimer_.Reset();
    if (!isPending_ || mode_ == nullptr) {
        return;
    }

    isPending_ = false;
    Refresh();
}

void TerrainEditorPanel::Refresh() noexcept {
    const TerrainEditBlock block = mode_->Block();
    inspector_->SetEnabled(block != TerrainEditBlock::NoLevel && block != TerrainEditBlock::Tryout);
    auto shown = RefreshNotice();
    if (shown) {
        shown = RefreshToolModes();
    }

    if (shown) {
        shown = RefreshDescription();
    }

    if (shown) {
        shown = RefreshTargets();
    }

    if (!shown) {
        Log::Warning(LogTerrainEditor, "The terrain panel could not show the current tool: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    layout_->Refresh();
}

Result<void> TerrainEditorPanel::RefreshNotice() noexcept {
    // edit layer의 까닭은 그 목록 아래에 보인다.
    const TerrainEditBlock found = mode_->Block();
    const TerrainEditBlock block =
        mode_->ShowsEditLayers() && IsTerrainLayerBlock(found) ? TerrainEditBlock::None : found;
    notice_->SetVisibility(PanelShown(block != TerrainEditBlock::None));
    // 편집할 수 없는 까닭이 먼저다.
    const usize unassigned = block == TerrainEditBlock::None ? mode_->UnassignedPatchCount() : 0;
    patches_->SetVisibility(PanelShown(unassigned != 0));
    const Optional<TerrainEditNotice> brush = block == TerrainEditBlock::None
                                                  ? mode_->ScriptBrushNotice()
                                                  : Optional<TerrainEditNotice>();
    scriptBrushNotice_->SetVisibility(PanelShown(brush.HasValue()));
    if (block != TerrainEditBlock::None) {
        return notice_->SetMessage(TerrainEditBlockText(block));
    }

    auto shown = unassigned != 0 ? patchNotice_->SetMessage(mode_->UnassignedPatchesText())
                                 : Result<void>::Success();
    if (shown && brush) {
        shown = scriptBrushNotice_->SetKind(brush->kind);
    }

    return shown && brush ? scriptBrushNotice_->SetMessage(brush->message) : Move(shown);
}

Result<void> TerrainEditorPanel::RefreshToolModes() noexcept {
    const TerrainToolMode mode = mode_->ToolMode();
    for (usize index = 0; index < TerrainToolModeCount; ++index) {
        const TerrainToolMode each = static_cast<TerrainToolMode>(index);
        tools_[index]->SetVisibility(PanelShown(each == mode));
        // 탭의 차례는 enum의 차례다. Manage 말고는 대상 지형이 있어야 한다.
        toolModes_->Segment(index)->SetEnabled(
            modes_->CanEdit() &&
            (each == TerrainToolMode::Manage || !(mode_->TerrainGuid() == Guid{})));
    }

    const uint64 value = static_cast<uint64>(mode);
    return toolModes_->HasValue(value) ? Result<void>::Success()
                                       : toolModes_->SetValues(Span<const uint64>(&value, 1));
}

Result<void> TerrainEditorPanel::RefreshDescription() noexcept {
    return ui::BindPlainLabel(*description_, shaper_, TerrainToolDescription(mode_->Tool()),
                              ui::NormalFontSize);
}

Result<void> TerrainEditorPanel::RefreshTargets() noexcept {
    if (auto collected = mode_->CollectTerrains(choices_); !collected) {
        return collected;
    }

    const bool isShown = choices_.Size() > 1 && mode_->Tool() != TerrainToolKind::New;
    targets_->SetVisibility(PanelShown(isShown));
    if (!isShown) {
        return Result<void>::Success();
    }

    // 항목의 글은 구분용이고(label은 겹칠 수 있다) 화면 글은 labelFor가 준다. label이 바뀌어도
    // 다시 넣는다.
    Array<String> keys(allocator_);
    Array<StringView> options(allocator_);
    int32 selected = -1;
    bool isSame = targets_->OptionCount() == choices_.Size();
    auto made = keys.TryReserve(choices_.Size());
    for (usize index = 0; made && index < choices_.Size(); ++index) {
        auto key = TryFormat(allocator_, "{}:{}", choices_[index].terrainGuid,
                             choices_[index].label.View());
        made = key ? keys.TryPushBack(Move(key.Value())) : Result<void>::Failure(key.Error());
        if (made) {
            made = options.TryPushBack(keys[index].View());
            isSame = isSame && targets_->OptionAt(index) == keys[index].View();
        }

        if (choices_[index].terrainGuid == mode_->TerrainGuid()) {
            selected = static_cast<int32>(index);
        }
    }

    if (made && !isSame) {
        made = targets_->SetOptions(options.View());
    }

    if (made && targets_->SelectedIndex() != selected) {
        made = targets_->Select(selected);
    }

    return made;
}

void TerrainEditorPanel::ChooseToolMode(TerrainToolMode mode) noexcept {
    if (mode_ != nullptr && (!modes_->CanEdit() || !mode_->SetToolMode(mode))) {
        // 화살표 키는 꺼진 탭으로도 옮긴다. 탭을 지금 것으로 되돌린다.
        Schedule();
    }
}

void TerrainEditorPanel::ChooseTarget(int32 index) noexcept {
    if (mode_ != nullptr && index >= 0 && static_cast<usize>(index) < choices_.Size() &&
        !mode_->SetTerrain(choices_[static_cast<usize>(index)].terrainGuid)) {
        // 그 사이 사라진 지형이다. 목록을 다시 맞춘다.
        Schedule();
    }
}

void TerrainEditorPanel::Browse() noexcept {
    if (mode_ != nullptr) {
        // 실패는 창이 로그로 남긴다.
        (void)dialog_->Open(mode_->ImportFolder());
    }
}

void TerrainEditorPanel::BrowseExport() noexcept {
    if (mode_ == nullptr) {
        return;
    }

    auto borrow = mode_->Settings().Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    if (!settings) {
        Log::Error(LogTerrainEditor, "The terrain panel could not read the tool settings: {Error}",
                   ErrorCodeName(settings.Error()));
        return;
    }

    // 지금 정한 파일의 이름으로 시작한다. 실패는 창이 로그로 남긴다.
    (void)dialog_->Save(mode_->ImportFolder(), settings.Value()->heightmapExportFile.View());
}

void TerrainEditorPanel::BrowseLayer(StringView layer) noexcept {
    if (mode_ == nullptr) {
        return;
    }

    // New와 Copy/Paste 도구에서 정하는 것은 가져올 파일이다.
    if (!mode_->ChoosesExportFile()) {
        // 실패는 창이 로그로 남긴다.
        (void)layerDialog_->Open(mode_->ImportFolder());
        return;
    }

    auto borrow = mode_->Settings().Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    if (!settings) {
        Log::Error(LogTerrainEditor, "The terrain panel could not read the tool settings: {Error}",
                   ErrorCodeName(settings.Error()));
        return;
    }

    // 지금 정한 파일의 이름으로 시작하고, 없으면 칠 layer의 이름이다(UE).
    const TerrainLayerFileSettings* file = settings.Value()->FindLayerFile(layer);
    const bool hasFile = file != nullptr && !file->exportFile.IsEmpty();
    const bool isVisibility = EqualsIgnoringAsciiCase(layer, EngineTerrainHoleLayerName);
    constexpr usize NameBytes = 128;
    StringBuilder<NameBytes> name(allocator_);
    if (auto made = AppendTerrainLayerFileName(
            isVisibility ? TerrainFileLayer::VisibilityName : layer, name);
        !made) {
        Log::Error(LogTerrainEditor,
                   "The export file name of layer {Layer} could not be made: {Error}", layer,
                   ErrorCodeName(made.Error()));
        return;
    }

    (void)layerDialog_->Save(mode_->ImportFolder(),
                             hasFile ? file->exportFile.View() : name.View());
}

void TerrainEditorPanel::BrowseRegion() noexcept {
    if (mode_ != nullptr) {
        // 실패는 창이 로그로 남긴다.
        (void)regionDialog_->Open(mode_->ImportFolder());
    }
}

void TerrainEditorPanel::SaveRegion(StringView folder,
                                    const TerrainRegionExport::Item& item) noexcept {
    if (item.layerInfo.IsNull()) {
        // 실패는 창이 로그로 남긴다.
        (void)regionDialog_->Save(folder, PanelRegionFileName);
        return;
    }

    constexpr usize NameBytes = 128;
    StringBuilder<NameBytes> name(allocator_);
    auto made = AppendTerrainLayerFileName(item.name.View(), name);
    if (made) {
        made = name.TryAppend(PanelRegionLayerExtension);
    }

    if (!made) {
        Log::Error(LogTerrainEditor,
                   "The export file name of layer {Layer} could not be made: "
                   "{Error}",
                   item.name.View(), ErrorCodeName(made.Error()));
        return;
    }

    (void)regionLayerDialog_->Save(folder, name.View(), item.name.View());
}

bool TerrainEditorPanel::IsSavingRegion() const noexcept {
    return regionDialog_->IsPending() || regionLayerDialog_->IsPending();
}

// --- 배치

Vec2 TerrainEditorPanel::ComputeDesiredSize(float scale) const noexcept {
    (void)scale;
    return stack_ ? stack_->SlotDesiredSize() : Vec2{};
}

Result<void> TerrainEditorPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (isPending_) {
        // 숨은 동안 온 알림이다. 배치 안에서는 요소를 바꾸지 않고 다음 프레임에 맞춘다.
        Schedule();
    }

    return stack_ ? stack_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
