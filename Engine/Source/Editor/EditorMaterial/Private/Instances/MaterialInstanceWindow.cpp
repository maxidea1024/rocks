#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceWindow.h"

#include "../Apply/MaterialApplyFlow.h"
#include "../EditorMaterialLog.h"
#include "../Functions/MaterialFunctionInstanceStandIn.h"
#include "../MaterialDependencies.h"
#include "../MaterialEditorCommands.h"
#include "../MaterialEditorIcons.h"
#include "../Preview/MaterialEditorPreferences.h"
#include "../Preview/MaterialFlatServices.h"
#include "../Preview/MaterialPreview.h"
#include "MaterialInstanceDetails.h"
#include "MaterialInstanceEditing.h"
#include "MaterialInstanceErrors.h"
#include "MaterialInstancePreview.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <Localization/Loc.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

// 기본 배치의 세부 몫이다(UE Standalone_MaterialInstanceEditor_Layout — viewport 0.7, 세부 0.3).
constexpr float InstanceDetailsShare = 0.3f;
// Platform Stats는 닫혀 있고, 열면 viewport 아래다.
constexpr float InstanceStatsShare = 0.3f;

constexpr TextLiteral InstanceViewportText =
    Loc("MaterialEditor.Instance.Tab.Viewport", "Viewport");
constexpr TextLiteral InstanceDetailsText = Loc("MaterialEditor.Instance.Tab.Details", "Details");
constexpr TextLiteral InstanceLayersText =
    Loc("MaterialEditor.Instance.Tab.LayerParameters", "Layer Parameters");
constexpr TextLiteral InstanceEditRejectedText =
    Loc("MaterialEditor.Instance.EditRejected", "The material instance was not changed");
constexpr TextLiteral FunctionInstanceEditRejectedText =
    Loc("MaterialEditor.FunctionInstance.EditRejected",
        "The material function instance was not changed");
constexpr TextLiteral FunctionInstanceParentCycleText =
    Loc("MaterialEditor.FunctionInstance.ParentCycle",
        "The chosen parent is already a child of this material function instance.");
constexpr TextLiteral InstanceParentCycleText =
    Loc("MaterialEditor.Instance.ParentCycle",
        "The chosen parent is already a child of this material instance.");

} // namespace

MaterialInstanceWindow::MaterialInstanceWindow(Allocator& allocator) noexcept
    : allocator_(allocator), previewAssets_(allocator) {
}

MaterialInstanceWindow::~MaterialInstanceWindow() noexcept {
    Release();
}

Result<void> MaterialInstanceWindow::Build(MaterialInstanceWindowArgs&& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr || !args.commandSet ||
        args.catalog == nullptr || args.preferences == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetEditorArgs& editor = *args.editor;
    const AssetDocument* document =
        editor.details.document != nullptr ? editor.details.document->AsAssetDocument() : nullptr;
    if (document == nullptr || editor.details.commands == nullptr ||
        editor.details.object.IsNull() || editor.details.assets == nullptr ||
        !editor.details.shaper || editor.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    released_ = false;
    assets_ = editor.details.assets;
    browsing_ = editor.details.browsing;
    window_ = editor.window;
    appliedEdits_ = editor.appliedEdits;
    if (appliedEdits_ != nullptr) {
        if (auto shown = appliedEdits_->SetShownWhileEditing(document->GetAssetId(), true);
            !shown) {
            // 놓으면 보이므로 창은 연다.
            Log::Warning(LogEditorMaterial,
                         "Values being dragged will show only when released ({Error})",
                         ErrorCodeName(shown.Error()));
        }
    }

    preferences_ = args.preferences;
    catalog_ = args.catalog;
    openAsset_ = Move(args.openAsset);
    asset_ = document->GetAssetId();
    instance_ = editor.details.object;
    Result<void> built = BuildDetails(args);
    if (built) {
        // 적용의 물음이 이 요소의 창에 뜬다.
        auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
        built = docks ? Result<void>::Success() : Result<void>::Failure(docks.Error());
        if (docks) {
            docks_ = Move(docks.Value());
        }
    }

    if (built) {
        built = BuildApply(args);
    }

    if (built) {
        built = BuildPreview(args);
    }

    // UE의 함수 인스턴스 창에는 이 탭이 없다.
    if (built && !isFunction_) {
        built = BuildPlatformStats(args);
    }

    if (built) {
        built = BuildErrors(args);
    }

    if (built) {
        built = BuildDocks(args);
    }

    if (built) {
        built = BuildCommands(args);
    }

    if (!built) {
        Release();
    }

    return built;
}

Result<void> MaterialInstanceWindow::BuildDetails(const MaterialInstanceWindowArgs& args) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    auto editing = UniquePtr<MaterialInstanceEditing>::TryMake(
        allocator_, allocator_, assets_->Packages(), *args.catalog, *editor.details.commands,
        editor.appliedEdits);
    if (!editing) {
        return Result<void>::Failure(editing.Error());
    }

    editing_ = Move(editing.Value());
    if (auto started = editing_->Start(*editor.details.document, instance_); !started) {
        return started;
    }

    isFunction_ = editing_->StandIn() != nullptr;
    // editing_은 이 창이 쥐고 Release에서 먼저 부서진다.
    MaterialInstanceWindow* self = this;
    editing_->SetOnRejected(MaterialInstanceEditing::RejectedHandler::CreateLambda(
        [self](StringView title, ErrorCode error) noexcept { self->ShowRejected(title, error); }));

    auto details = MakeDetails(args, MaterialInstanceDetailsView::Parameters);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    details_ = Move(details.Value());
    if (!isFunction_) {
        auto layers = MakeDetails(args, MaterialInstanceDetailsView::Layers);
        if (!layers) {
            return Result<void>::Failure(layers.Error());
        }

        layerDetails_ = Move(layers.Value());
    }

    editing_->SetOnRowsChanged(
        MaterialInstanceEditing::ChangeHandler::CreateLambda([self]() noexcept {
            for (const SharedPtr<MaterialInstanceDetails>& shown :
                 {self->details_, self->layerDetails_}) {
                if (shown) {
                    shown->NoteRowsChanged();
                }
            }
        }));
    return Result<void>::Success();
}

Result<SharedPtr<MaterialInstanceDetails>>
MaterialInstanceWindow::MakeDetails(const MaterialInstanceWindowArgs& args,
                                    MaterialInstanceDetailsView view) noexcept {
    using DetailsResult = Result<SharedPtr<MaterialInstanceDetails>>;
    auto details = SharedPtr<MaterialInstanceDetails>::TryMake(allocator_, allocator_);
    if (!details) {
        return details;
    }

    MaterialInstanceWindow* self = this;
    const AssetEditorArgs& editor = *args.editor;
    ShellExtensions* extensions = args.extensions;
    const MaterialEditorSettings& settings = preferences_->Values();
    MaterialInstanceDetailsArgs detailsArgs{
        .details = editor.details,
        .makeDetails =
            AssetDetailsFactory::CreateLambda([extensions](const AssetDetailsArgs& made) noexcept {
                return extensions->MakeAssetDetails(made);
            }),
        .editing = editing_.Get(),
        .view = view,
        .packages = &assets_->Packages(),
        .catalog = &args.catalog->Catalog(),
        .filter = {.showInactive = settings.showInactiveParameters,
                   .onlyOverridden = settings.showOnlyOverriddenParameters},
        .readPath = Delegate<Result<void>(AssetId, String&)>::CreateLambda(
            [self](AssetId asset, String& out) noexcept { return self->ReadPath(asset, out); }),
        .saveSibling = Delegate<void()>::CreateLambda([self]() noexcept { self->SaveSibling(); }),
        .saveChild = Delegate<void()>::CreateLambda([self]() noexcept { self->SaveChild(); }),
        .saveLayerChild = Delegate<void(Guid, MaterialLayerSlot)>::CreateLambda(
            [self](Guid layerId, MaterialLayerSlot slot) noexcept {
                self->SaveLayerChild(layerId, slot);
            }),
        .onOnlyOverriddenChanged = Delegate<void(bool)>::CreateLambda(
            [self](bool isOnly) noexcept { self->SetShowsOnlyOverridden(isOnly); }),
        .platform = {.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText},
        .notify = Delegate<void(Text)>::CreateLambda(
            [self](Text text) noexcept { self->ShowPasteProblem(Move(text)); })};
    if (auto started = details.Value()->Start(Move(detailsArgs)); !started) {
        return DetailsResult::Failure(started.Error());
    }

    return details;
}

Result<void> MaterialInstanceWindow::BuildPreview(const MaterialInstanceWindowArgs& args) noexcept {
    auto flat = MakeShellFlatServices(allocator_, args.editor->preview, args.openSettings, asset_);
    if (!flat) {
        return Result<void>::Failure(flat.Error());
    }

    auto preview = SharedPtr<MaterialPreview>::TryMake(allocator_, allocator_);
    if (!preview) {
        return Result<void>::Failure(preview.Error());
    }

    preview_ = Move(preview.Value());
    return preview_->Build(*args.editor, *preferences_,
                           {.applying = apply_.Get(),
                            .viewports = args.viewports,
                            .flat = Move(flat.Value()),
                            .values = ReadPreviewValues()});
}

MaterialPreviewValues MaterialInstanceWindow::ReadPreviewValues() const noexcept {
    // 함수 인스턴스는 임시 인스턴스가 같은 사슬을 갖는다.
    const MaterialFunctionInstanceStandIn* const standIn = editing_->StandIn();
    MaterialPreviewValues values = ReadMaterialInstancePreview(
        assets_->Packages(), standIn != nullptr ? standIn->Instance() : instance_);
    if (values.problem == MaterialPreviewProblem::None &&
        editing_->ListError() != ErrorCode::None) {
        values.problem = MaterialPreviewProblem::MissingParent;
    }

    // 함수 인스턴스의 까닭은 미리보기가 적용한 상태에서 읽는다.
    values.notice = isFunction_ ? MaterialPreviewNotice::None : PreviewNotice();
    return values;
}

Result<void> MaterialInstanceWindow::BuildDocks(const MaterialInstanceWindowArgs& args) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = args.editor->details.shaper;
    ui::DockManager& area = *docks_;
    area.SetTextShaper(shaper);
    auto viewport = ui::MakeDockTabSpawner(allocator_, shaper, InstanceViewportText,
                                           SharedPtr<ui::Element>(preview_->Viewport()));
    if (!viewport) {
        return Result<void>::Failure(viewport.Error());
    }

    auto details = ui::MakeDockTabSpawner(allocator_, shaper, InstanceDetailsText,
                                          details_->Element(), details_->Lease());
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    Result<void> ready =
        area.RegisterSpawner(MaterialInstanceEditorViewportTab, Text(InstanceViewportText), {},
                             ui::DockRole::Panel, true, true, Move(viewport.Value()));
    if (ready) {
        ready = area.RegisterSpawner(MaterialInstanceEditorDetailsTab, Text(InstanceDetailsText),
                                     {}, ui::DockRole::Panel, true, true, Move(details.Value()));
    }

    if (ready && layerDetails_) {
        auto layers = ui::MakeDockTabSpawner(allocator_, shaper, InstanceLayersText,
                                             layerDetails_->Element(), layerDetails_->Lease());
        ready =
            layers ? area.RegisterSpawner(MaterialInstanceEditorLayersTab, Text(InstanceLayersText),
                                          {}, ui::DockRole::Panel, true, true, Move(layers.Value()))
                   : Result<void>::Failure(layers.Error());
        if (ready) {
            ready = area.SetTabIcon(MaterialInstanceEditorLayersTab, MaterialLayersIcon);
        }
    }

    if (ready) {
        ready = area.SetTabIcon(MaterialInstanceEditorViewportTab, panel_icons::Viewport);
    }

    if (ready) {
        ready = area.SetTabIcon(MaterialInstanceEditorDetailsTab, panel_icons::Details);
    }

    if (ready && platformStats_) {
        ready = platformStats_->Register(docks_, MaterialInstanceEditorPlatformStatsTab);
    }

    if (ready && args.viewports != nullptr) {
        ready = RegisterPreviewScene(args);
    }

    if (ready) {
        ready = area.OpenTab(MaterialInstanceEditorViewportTab);
    }

    if (ready) {
        ready = area.DockAtEdge(MaterialInstanceEditorDetailsTab, ui::DockSide::Right,
                                InstanceDetailsShare);
    }

    // 세부와 한 묶음이고 세부가 앞이다(UE).
    if (ready && layerDetails_) {
        ready = area.Dock(MaterialInstanceEditorLayersTab, MaterialInstanceEditorDetailsTab,
                          ui::DockSide::Center);
        if (ready) {
            ready = area.ActivateTab(MaterialInstanceEditorDetailsTab);
        }
    }

    if (ready) {
        ready = area.SetHideTabWell(MaterialInstanceEditorViewportTab, true);
    }

    if (ready && platformStats_) {
        ready = area.SetClosedPlace(MaterialInstanceEditorPlatformStatsTab,
                                    MaterialInstanceEditorViewportTab, ui::DockSide::Bottom,
                                    InstanceStatsShare);
    }

    // 미리보기 설정은 닫혀 있고, 열면 세부와 한 묶음이다(UE).
    if (ready && previewScene_) {
        ready = area.SetClosedPlace(MaterialInstanceEditorPreviewSceneTab,
                                    MaterialInstanceEditorDetailsTab, ui::DockSide::Center);
    }

    if (ready && previewScene_) {
        ConnectPreviewSceneTab(*preview_->Viewport(), docks_,
                               MaterialInstanceEditorPreviewSceneTab);
    }

    return ready;
}

Result<void>
MaterialInstanceWindow::RegisterPreviewScene(const MaterialInstanceWindowArgs& args) noexcept {
    auto made = SharedPtr<PreviewSceneTab>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 탭의 Release가 미리보기의 Release보다 먼저다.
    const MaterialPreview* preview = preview_.Get();
    if (auto started =
            made.Value()->Start({.viewports = args.viewports,
                                 .settings = args.editor->preview.settings,
                                 .commands = args.editor->preview.commands,
                                 .shaper = args.editor->details.shaper,
                                 .scene = Delegate<EditorPreviewScene*()>::CreateLambda(
                                     [preview]() noexcept { return preview->Scene(); })});
        !started) {
        return started;
    }

    previewScene_ = Move(made.Value());
    return RegisterPreviewSceneTab(allocator_, *docks_, MaterialInstanceEditorPreviewSceneTab,
                                   previewScene_);
}

Result<void>
MaterialInstanceWindow::BuildCommands(const MaterialInstanceWindowArgs& args) noexcept {
    auto made = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *args.commandSet,
                                                    *args.editor->bindings);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 목록은 창보다 오래 살 수 있어 창을 약하게 쥔다. canExecute가 셋을 쥐는 것은 목록이 셋을
    // 참조로 쥐기 때문이다.
    const WeakPtr<MaterialInstanceWindow> weak = WeakFromThis();
    commands_ = Move(made.Value());
    // 두 창에 하나씩만 있는 명령이다.
    if (auto mapped =
            isFunction_ ? commands_->Map(MaterialInstanceEditorApplyCommand,
                                         MaterialApplyAction(WeakPtr<MaterialApplyFlow>(apply_)))
                        : commands_->Map(MaterialInstanceEditorPlatformStatsCommand,
                                         MaterialTabToggle(WeakPtr<ui::DockManager>(docks_),
                                                           MaterialInstanceEditorPlatformStatsTab));
        !mapped) {
        return mapped;
    }

    return commands_->Map(
        MaterialInstanceEditorShowInactiveCommand,
        {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
             if (const SharedPtr<MaterialInstanceWindow> window = weak.Lock()) {
                 window->SetShowsInactive(!window->ShowsInactive());
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([weak, set = args.commandSet]() noexcept {
             const SharedPtr<MaterialInstanceWindow> window = weak.Lock();
             return window && !window->IsReleased();
         }),
         .isChecked = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<MaterialInstanceWindow> window = weak.Lock();
             return window && window->ShowsInactive();
         })});
}

void MaterialInstanceWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    if (previewScene_) {
        previewScene_->Release();
    }

    if (preview_) {
        preview_->Release();
    }

    if (platformStats_) {
        platformStats_->Release();
    }

    // 적용의 물음이 오류를 읽으므로 먼저 멈춘다.
    if (apply_) {
        apply_->Stop();
    }

    errors_.Reset();
    openAsset_ = {};
    // 적던 값을 놓으며 쓸 수 있어 편집보다 세부를 먼저 놓는다.
    for (SharedPtr<MaterialInstanceDetails>* shown : {&layerDetails_, &details_}) {
        if (*shown) {
            (*shown)->Stop();
            shown->Reset();
        }
    }

    editing_.Reset();
    // 가리키던 미리보기와 세부를 놓았다.
    apply_.Reset();
    previewSources_.Reset();
    if (appliedEdits_ != nullptr) {
        (void)appliedEdits_->SetShownWhileEditing(asset_, false);
    }

    appliedEdits_ = nullptr;
    assets_ = nullptr;
    browsing_ = nullptr;
    window_ = nullptr;
    preferences_ = nullptr;
    catalog_ = nullptr;
    instance_ = {};
}

void MaterialInstanceWindow::Update() noexcept {
    if (released_) {
        return;
    }

    editing_->Flush();
    details_->Update();
    if (layerDetails_) {
        layerDetails_->Update();
    }

    UpdateApply();
    preview_->SetValues(ReadPreviewValues());
    preview_->Update();
    UpdateErrors();
    UpdatePlatformStats();
}

bool MaterialInstanceWindow::NeedsFrames() const noexcept {
    return !released_ && (editing_->HasPending() || preview_->NeedsFrames() ||
                          PlatformStatsNeedFrames() || WantsErrors());
}

bool MaterialInstanceWindow::ShowsInactive() const noexcept {
    return !released_ && details_->Filter().showInactive;
}

void MaterialInstanceWindow::SetShowsInactive(bool isShown) noexcept {
    if (released_) {
        return;
    }

    MaterialInstanceFilter filter = details_->Filter();
    filter.showInactive = isShown;
    details_->SetFilter(filter);
    if (layerDetails_) {
        layerDetails_->SetFilter(filter);
    }

    // 저장하지 못한 까닭은 preferences가 남긴다. 이 창에는 이미 보인다.
    (void)preferences_->SetShowInactiveParameters(isShown);
}

void MaterialInstanceWindow::SetShowsOnlyOverridden(bool isOnly) noexcept {
    MaterialInstanceFilter filter = details_->Filter();
    filter.onlyOverridden = isOnly;
    details_->SetFilter(filter);
    if (layerDetails_) {
        layerDetails_->SetFilter(filter);
    }

    // 저장하지 못한 까닭은 preferences가 남긴다. 이 창에는 이미 보인다.
    (void)preferences_->SetShowOnlyOverriddenParameters(isOnly);
}

void MaterialInstanceWindow::ShowRejected(StringView title, ErrorCode error) noexcept {
    // 까닭은 편집이 로그에 남겼다.
    if (window_ == nullptr) {
        return;
    }

    const bool isCycle = error == ErrorCode::CycleDetected;
    ui::NotificationInfo notice(allocator_);
    notice.text = Text(isFunction_ ? FunctionInstanceEditRejectedText : InstanceEditRejectedText);
    notice.subText =
        isCycle ? Text(isFunction_ ? FunctionInstanceParentCycleText : InstanceParentCycleText)
                : Text::Format(Text(Invariant("{Title}: {Error}")),
                               {{"Title", Text::FromValue(title)},
                                {"Error", Text::FromValue(ErrorCodeName(error))}});
    notice.defaultState = ui::NotificationCompletionState::Fail;
    window_->Notify(Move(notice), !isCycle);
}

void MaterialInstanceWindow::ShowPasteProblem(Text text) noexcept {
    if (window_ == nullptr) {
        return;
    }

    ui::NotificationInfo notice(allocator_);
    notice.text = Move(text);
    notice.defaultState = ui::NotificationCompletionState::Fail;
    window_->Notify(Move(notice), true);
}

Result<void> MaterialInstanceWindow::ReadPath(AssetId asset, String& out) const noexcept {
    if (assets_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto entry = assets_->Service().Index().FindById(asset);
    return entry ? out.TryAssign(entry.Value()->path.View()) : Result<void>::Failure(entry.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
