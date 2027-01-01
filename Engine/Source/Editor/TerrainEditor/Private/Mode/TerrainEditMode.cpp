// 지형 편집 모드의 켜고 끄기, 도구와 대상(Docs/Design/Terrain 7.9.4절). 입력은
// TerrainEditModeInput.cpp, 붓은 TerrainEditModeBrush.cpp, 경사로는 TerrainEditModeRamp.cpp,
// Mirror는 TerrainEditModeMirror.cpp, 영역 복사는 TerrainEditModeRegion.cpp, spline은
// TerrainEditModeSpline.cpp, 새 지형과 파일 읽기는 TerrainEditModeNew.cpp, Import/Export는
// TerrainEditModeTransfer.cpp다.
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditLayers/TerrainEditLayerEditing.h"
#include "../EditLayers/TerrainEditLayerList.h"
#include "../Layers/TerrainLayerList.h"
#include "../Layers/TerrainNewLayerEditing.h"
#include "../Layers/TerrainPaintLayerEditing.h"
#include "../ScriptBrush/TerrainScriptBrushEditing.h"
#include "../ScriptBrush/TerrainScriptBrushList.h"
#include "../TerrainEditorLog.h"
#include "../Panel/TerrainEditorPanel.h"
#include "../Tools/Spline/TerrainSplineDrag.h"
#include "../Tools/Spline/TerrainSplineEditing.h"
#include "../Tools/TerrainRegionStep.h"
#include "TerrainEditCommands.h"
#include "TerrainEditDialogPrompter.h"
#include "TerrainLayerBlock.h"

#include <AssetDatabase/AssetService.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeDesc.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Inspector/InspectorModuleApi.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <PlatformWindow/Clipboard.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainSelection.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorBrushBindings.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <UiFramework/Application/Commands.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr Guid TerrainModeCommand{TerrainEditCommandDomain, 100};
constexpr TextLiteral TerrainModeName = Loc("TerrainEditor.Mode.Name", "Terrain");
constexpr ui::VectorImageKey TerrainModeIcon = ui::VectorImageKey::FromPath("Terrain/Mode");

} // namespace

TerrainEditMode::TerrainEditMode(Allocator& allocator, TerrainEditorWorldService& service,
                                 editor::EditorModeManager& modes,
                                 UniquePtr<TerrainEditPrompter> prompter,
                                 const ui::Platform& platform) noexcept
    : allocator_(allocator), service_(service), modes_(modes), prompter_(Move(prompter)),
      reader_(platform::PhysicalFileSystem()), weights_(platform::PhysicalFileSystem()),
      writer_(platform::PhysicalFileSystem()), clipboard_(platform), splineClipboard_(platform),
      regionFile_(platform::PhysicalFileSystem(), service.FileFormats()) {
}

TerrainEditMode::~TerrainEditMode() {
    Stop();
}

// --- 켜고 끄기

Result<void> TerrainEditMode::Enter(const editor::PanelServices& services) noexcept {
    Result<void> started = Start(services);
    if (!started) {
        Stop();
    }

    return started;
}

Result<void> TerrainEditMode::Start(const editor::PanelServices& services) noexcept {
    editor::EditorLevelSession* levels = services.levels;
    if (levels == nullptr || !levels->IsOpen() || levels->GetWorld() == nullptr ||
        levels->Document() == nullptr || levels->Types() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    World& world = *levels->GetWorld();
    editor::WorldDocument& level = *levels->Document();
    AssetService* assets = services.assets != nullptr && services.assets->IsOpen()
                               ? &services.assets->Service()
                               : nullptr;
    auto preferences = UniquePtr<TerrainToolPreferences>::TryMake(
        allocator_, services.settings, platform::PhysicalFileSystem(), assets, world.Objects());
    if (!preferences) {
        return Result<void>::Failure(preferences.Error());
    }

    auto document = UniquePtr<TerrainToolDocument>::TryMake(allocator_, allocator_);
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    preferences_ = Move(preferences.Value());
    const TerrainToolPreferences::Values stored = preferences_->Load();
    const TerrainLayerInfoFolder& folder = preferences_->LayerInfoFolder();
    const auto fill = [&stored, &folder,
                       kept = &keptRegion_](TerrainToolSettings& settings) noexcept {
        settings.material.asset = stored.material;
        settings.brushComponentSize = stored.brushComponentSize;
        settings.brushComponentIncludesBorder = stored.brushComponentIncludesBorder;
        settings.brushTexture.asset = stored.brushTexture;
        settings.brushImage = stored.brushImage;
        settings.sculpt = stored.sculpt;
        settings.paint = stored.paint;
        settings.mirror = stored.mirror;
        settings.region = stored.region;
        settings.newRegionGridSize = stored.newRegionGridSize;
        settings.resizeMode = stored.resizeMode;
        settings.importTransform = stored.importTransform;
        settings.alphamapType = stored.alphamapType;
        if (*kept) {
            const TerrainRegionToolState& state = **kept;
            settings.regionLocation = state.box.location;
            settings.regionRotation = state.box.yaw;
            settings.regionSize = state.box.size;
            settings.regionHeightBase = state.heights.base;
            settings.regionHeightScale = state.heights.scale;
        }

        settings.applyWithoutMovingSculpt = stored.applyWithoutMovingSculpt;
        settings.applyWithoutMovingPaint = stored.applyWithoutMovingPaint;
        settings.showsUnusedLayers = stored.showsUnusedLayers;
        settings.usesLayerInfoFolder = folder.isUsed;
        // 실패(할당)하면 빈 경로라 레벨 옆의 폴더를 쓴다.
        (void)settings.layerInfoFolder.TryAssign(folder.path.View());
    };
    if (auto started = document.Value()->Start(*levels->Types(), world.Objects().Names(),
                                               TerrainToolDocument::Fill::CreateLambda(fill));
        !started) {
        return started;
    }

    document_ = Move(document.Value());
    auto target =
        UniquePtr<TerrainToolTarget>::TryMake(allocator_, world, service_, level.History());
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    target_ = Move(target.Value());
    target_->AdoptEditLayers(Move(keptEditLayers_));
    auto newTool = UniquePtr<TerrainNewTool>::TryMake(allocator_, *document_);
    if (!newTool) {
        return Result<void>::Failure(newTool.Error());
    }

    new_ = Move(newTool.Value());
    auto ramp = UniquePtr<TerrainRampTool>::TryMake(allocator_, *target_);
    if (!ramp) {
        return Result<void>::Failure(ramp.Error());
    }

    ramp_ = Move(ramp.Value());
    // 단추와 다른 viewport가 옮긴 점을 따라온다.
    ramp_->SetOnGizmoMoved(
        Delegate<void()>::CreateLambda([this]() noexcept { modes_.RequestUpdate(); }));
    auto mirror = UniquePtr<TerrainMirrorTool>::TryMake(allocator_, *document_, *target_);
    if (!mirror) {
        return Result<void>::Failure(mirror.Error());
    }

    mirror_ = Move(mirror.Value());
    auto region = UniquePtr<TerrainRegionGizmo>::TryMake(allocator_, *document_, *target_);
    if (!region) {
        return Result<void>::Failure(region.Error());
    }

    region_ = Move(region.Value());
    auto importGizmo = UniquePtr<TerrainImportGizmo>::TryMake(allocator_, *document_, *target_);
    if (!importGizmo) {
        return Result<void>::Failure(importGizmo.Error());
    }

    importGizmo_ = Move(importGizmo.Value());
    if (auto made = MakeSplines(stored.splines); !made) {
        return made;
    }

    if (auto made = MakePaintLayers(services); !made) {
        return made;
    }

    if (auto made = MakeEditLayers(services); !made) {
        return made;
    }

    levelDocument_ = &level;
    if (auto made = MakeScriptBrushes(); !made) {
        return made;
    }

    auto stroke = UniquePtr<TerrainToolStroke>::TryMake(allocator_, *target_);
    if (!stroke) {
        return Result<void>::Failure(stroke.Error());
    }

    stroke_ = Move(stroke.Value());
    auto brush = UniquePtr<TerrainBrushStroke>::TryMake(allocator_, *target_);
    if (!brush) {
        return Result<void>::Failure(brush.Error());
    }

    brush_ = Move(brush.Value());
    if (auto listening = Listen(); !listening) {
        return listening;
    }

    services_ = &services;
    BuildCommands(services);
    if (TerrainWorldDisplay* display = target_->Display(); display != nullptr) {
        display->SetToolsActive(true);
    }

    // 지금 있는 지형은 새로 생긴 것이 아니다. New를 쓰다 끝낸 모드도 지형이 있으면 Select로
    // 시작한다.
    (void)TakeNewTerrain();
    if (kind_ == TerrainToolKind::New) {
        kind_ = TerrainToolKind::Select;
    }

    // 지형 말고 고른 것은 놓는다(UE FEdModeLandscape::Enter). 그대로 두면 이 모드에서 고를 수 없는
    // Actor가 Delete로 지워진다.
    SelectOnly(SelectedTerrainActor());
    isSelectionStale_ = true;
    RefreshTarget();
    // 켜 있지 않은 동안 다른 창이 복사했거나 다른 레벨이 열렸을 수 있다.
    ImportRegion();
    ResetDistantRegion();
    ChangeTool(kind_);
    // 켤 때는 보내지 않는다. Inspector는 레벨 선택인 지형 Actor를 보인다.
    NotePicked();
    if (TerrainEditorWorldService::FollowsViewMode(world)) {
        view_.Enter();
    }

    // UE도 모드에 들어갈 때 모두 다시 만든다. 결과가 같으면 아무것도 바뀌지 않는다.
    if (auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->RequestAllSplineUpdates();
        // 칠한 자리의 grass가 빨리 따라오게 한다(6.8.2절 "우선 모드").
        subsystem->Grass().SetPrioritized(true);
    }

    return Result<void>::Success();
}

Result<void> TerrainEditMode::Listen() noexcept {
    if (auto added = levelDocument_->History().AddListener(*this); !added) {
        return added;
    }

    isListeningHistory_ = true;
    if (auto added = levelDocument_->Selection().AddListener(*this); !added) {
        return added;
    }

    isListeningSelection_ = true;
    if (auto added = document_->History().AddListener(settingsListener_); !added) {
        return added;
    }

    isListeningSettings_ = true;
    if (auto added = document_->Document().AddListener(settingsListener_); !added) {
        return added;
    }

    isListeningRevision_ = true;
    service_.BrushImages().SetOnDropped(
        Delegate<void()>::CreateLambda([this]() noexcept { MarkStale(); }));
    service_.HoleMasks().SetOnDropped(
        Delegate<void()>::CreateLambda([this]() noexcept { MarkStale(); }));
    if (TerrainEditorMerge* const merge = target_->Merge(); merge != nullptr) {
        merge->BrushBindings().SetPlaceSource(Delegate<TerrainScriptBrushPlace()>::CreateLambda(
            [this]() noexcept { return ScriptBrushPlace(); }));
    }

    return Result<void>::Success();
}

void TerrainEditMode::Exit() noexcept {
    FinishPress();
    if (const Optional<TerrainToolPreferences::Values> values = ReadValues(); values) {
        // 실패는 Save가 로그로 남긴다. 모드는 그대로 끝난다.
        const Result<TerrainLayerInfoFolder> folder =
            TerrainLayerInfoFolder::Read(*document_, allocator_);
        (void)(folder ? preferences_->Save(*values, folder.Value()) : preferences_->Save(*values));
    }

    if (TerrainEditorWorldService::FollowsViewMode(target_->GetWorld())) {
        view_.Exit();
    }

    // UE FEdModeLandscape::Exit와 같다. 지형의 이동 gizmo가 갑자기 나타나지 않는다.
    const uint64 selectionSerial = levelDocument_->Selection().Serial();
    SelectOnly({});
    // 레벨 선택이 앞에도 비어 있었으면 위에서 알림이 없다. 고른 component가 Inspector에 남지 않게
    // 한다.
    if (isInspecting_ && levelDocument_->Selection().Serial() == selectionSerial) {
        services_->levels->RequestInspect({});
    }

    Stop();
}

void TerrainEditMode::Stop() noexcept {
    // 쓰던 파일은 버리지 않는다. 쓰지 못한 까닭은 writer_가 로그에 남긴다.
    (void)writer_.Finish();
    regionFile_.Stop();

    // 켜다가 실패했으면 앞에 둔 상자를 그대로 둔다.
    if (document_) {
        keptRegion_ =
            clip_ ? TerrainRegionToolState::Read(*document_) : Optional<TerrainRegionToolState>();
        if (keptRegion_ && !keptRegion_->isPlaced) {
            keptRegion_ = {};
        }
    }

    service_.BrushImages().SetOnDropped({});
    service_.BrushImages().Clear();
    service_.HoleMasks().SetOnDropped({});
    if (splineDrag_) {
        LeaveSplines();
    }

    if (target_) {
        if (TerrainWorldSubsystem* subsystem = target_->Subsystem()) {
            subsystem->Grass().SetPrioritized(false);
        }

        if (TerrainEditorMerge* const merge = target_->Merge(); merge != nullptr) {
            merge->BrushBindings().SetPlaceSource({});
        }

        target_->ReleaseEditLayers(keptEditLayers_);
        ClearBrush();
        if (TerrainWorldDisplay* display = target_->Display(); display != nullptr) {
            display->SetToolDisplay({});
            display->SetToolsActive(false);
        }
    }

    if (isListeningRevision_) {
        document_->Document().RemoveListener(settingsListener_);
    }

    if (isListeningSettings_) {
        document_->History().RemoveListener(settingsListener_);
    }

    if (isListeningSelection_) {
        levelDocument_->Selection().RemoveListener(*this);
    }

    if (isListeningHistory_) {
        levelDocument_->History().RemoveListener(*this);
    }

    isListeningRevision_ = false;
    isListeningSettings_ = false;
    isListeningSelection_ = false;
    isListeningHistory_ = false;
    levelDocument_ = nullptr;
    services_ = nullptr;

    // 빌린 쪽부터 부순다.
    commands_ = {};
    sizing_.Reset();
    brush_.Reset();
    stroke_.Reset();
    layerList_.Reset();
    newLayers_.Reset();
    layers_.Reset();
    scriptBrushList_.Reset();
    scriptBrushes_.Reset();
    editLayerList_.Reset();
    editLayers_.Reset();
    splineDrag_.Reset();
    splines_.Reset();
    importGizmo_.Reset();
    region_.Reset();
    mirror_.Reset();
    ramp_.Reset();
    new_.Reset();
    target_.Reset();
    document_.Reset();
    preferences_.Reset();

    press_ = Press::None;
    addsAllowed_ = false;
    removesAllowed_ = false;
    pickedFlatten_ = {};
    flattenCenter_ = {};
    direction_ = {};
    ForgetHover();
    isPointerInside_ = false;
    reader_.Clear();
    ForgetAfterReading();
    weights_.Clear();
    isChoosingImport_ = false;
    newNotice_ = {};
    importQuestion_ = {};
    placeQuestion_ = {};
    transferNotice_ = {};
    resizeFailed_ = false;
    known_.Clear();
    noted_.Clear();
    notedTerrain_ = Guid{};
    isInspecting_ = false;
    stopsSplineDrag_ = false;
    brushKeys_.Clear();
    brushComponents_.Clear();
    isStale_ = false;
    isSelectionStale_ = false;
}

void TerrainEditMode::BuildCommands(const editor::PanelServices& services) noexcept {
    const ui::CommandSet* set = services.commands != nullptr
                                    ? services.commands->FindSet(TerrainEditCommandSetName)
                                    : nullptr;
    if (set == nullptr) {
        Log::Warning(LogTerrainEditor,
                     "The terrain editor commands are not registered; terrain tools have no keys");
        return;
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *set,
                                                    services.commands->Bindings());
    Result<void> mapped = list ? Result<void>::Success() : Result<void>::Failure(list.Error());
    const auto mapWhen = [&](const Guid& id, const auto& run, const auto& canRun,
                             bool repeat) noexcept {
        if (mapped) {
            mapped = list.Value()->Map(id, {.execute = Delegate<void()>::CreateLambda(run),
                                            .canExecute = Delegate<bool()>::CreateLambda(canRun),
                                            .repeat = repeat});
        }
    };
    const auto map = [&](const Guid& id, const auto& run, bool repeat) noexcept {
        mapWhen(id, run, [this]() noexcept { return modes_.CanEdit(); }, repeat);
    };
    const auto mapStrength = [&](const Guid& id, const auto& run) noexcept {
        const auto canRun = [this]() noexcept { return modes_.CanEdit() && UsesBrushStrength(); };
        mapWhen(id, run, canRun, true);
    };
    map(TerrainPreviousToolCommand, [this]() noexcept { StepTool(-1); }, false);
    map(TerrainNextToolCommand, [this]() noexcept { StepTool(1); }, false);
    map(TerrainDecreaseBrushSizeCommand, [this]() noexcept { StepBrushSize(-1); }, true);
    map(TerrainIncreaseBrushSizeCommand, [this]() noexcept { StepBrushSize(1); }, true);
    mapStrength(TerrainDecreaseBrushStrengthCommand, [this]() noexcept { StepBrushStrength(-1); });
    mapStrength(TerrainIncreaseBrushStrengthCommand, [this]() noexcept { StepBrushStrength(1); });
    const auto canFade = [this]() noexcept { return modes_.CanEdit() && UsesBrushFalloff(); };
    const auto fade = [this]() noexcept { StepBrushFalloff(-1); };
    const auto widen = [this]() noexcept { StepBrushFalloff(1); };
    mapWhen(TerrainDecreaseBrushFalloffCommand, fade, canFade, true);
    mapWhen(TerrainIncreaseBrushFalloffCommand, widen, canFade, true);
    const auto canRotate = [this]() noexcept { return modes_.CanEdit() && CanRotateBrush(); };
    const auto rotateBack = [this]() noexcept { StepBrushRotation(-1); };
    const auto rotate = [this]() noexcept { StepBrushRotation(1); };
    mapWhen(TerrainDecreaseBrushRotationCommand, rotateBack, canRotate, true);
    mapWhen(TerrainIncreaseBrushRotationCommand, rotate, canRotate, true);
    if (!mapped) {
        Log::Warning(LogTerrainEditor,
                     "The terrain editor keys could not be connected: {Error}; terrain tools have "
                     "no keys",
                     ErrorCodeName(mapped.Error()));
        return;
    }

    commands_ = Move(list.Value());
}

// --- 도구

TerrainTool* TerrainEditMode::ActiveTool() noexcept {
    switch (kind_) {
    case TerrainToolKind::Select:
        return &select_;
    case TerrainToolKind::Add:
        return &add_;
    case TerrainToolKind::Delete:
        return &delete_;
    case TerrainToolKind::New:
    case TerrainToolKind::ImportExport:
    case TerrainToolKind::Resize:
    case TerrainToolKind::Splines:
    case TerrainToolKind::ScriptBrush:
    case TerrainToolKind::Sculpt:
    case TerrainToolKind::Erase:
    case TerrainToolKind::Smooth:
    case TerrainToolKind::Flatten:
    case TerrainToolKind::Ramp:
    case TerrainToolKind::Erosion:
    case TerrainToolKind::HydroErosion:
    case TerrainToolKind::Noise:
    case TerrainToolKind::Visibility:
    case TerrainToolKind::Mirror:
    case TerrainToolKind::CopyPaste:
    case TerrainToolKind::Mask:
    case TerrainToolKind::Paint:
    case TerrainToolKind::PaintSmooth:
    case TerrainToolKind::PaintFlatten:
    case TerrainToolKind::PaintNoise:
    case TerrainToolKind::PaintMask:
        break;
    }

    return nullptr;
}

bool TerrainEditMode::SetTool(TerrainToolKind kind) noexcept {
    if (kind != TerrainToolKind::New && target_->Info() == nullptr) {
        return false;
    }

    if (kind == kind_) {
        return true;
    }

    FinishPress();
    ChangeTool(kind);
    modes_.RequestUpdate();
    return true;
}

void TerrainEditMode::StepTool(int32 step) noexcept {
    const Span<const TerrainToolKind> tools = TerrainToolsOf(ToolMode());
    int32 now = 0;
    for (usize index = 0; index < tools.Size(); ++index) {
        now = tools[index] == kind_ ? static_cast<int32>(index) : now;
    }

    const int32 next = math::Clamp(now + step, 0, static_cast<int32>(tools.Size()) - 1);
    (void)SetTool(tools[static_cast<usize>(next)]);
}

bool TerrainEditMode::SetToolMode(TerrainToolMode mode) noexcept {
    return mode == ToolMode() || SetTool(remembered_[static_cast<usize>(mode)]);
}

void TerrainEditMode::ChangeTool(TerrainToolKind kind) noexcept {
    ClearBrush();
    pickedFlatten_ = {};
    direction_.ForgetPosition();
    ramp_->Clear();
    mirror_->End();
    region_->End();
    EndTransfer();
    regionFile_.Forget();
    const bool wasSplines = kind_ == TerrainToolKind::Splines;
    if (wasSplines) {
        LeaveSplines();
    }

    if (kind_ == TerrainToolKind::ScriptBrush && kind != TerrainToolKind::ScriptBrush) {
        ReleaseScriptBrushes();
    }

    kind_ = kind;
    remembered_[static_cast<usize>(ToolMode())] = kind;
    if (ToolMode() != TerrainToolMode::Manage) {
        lastEditing_ = ToolMode();
    }

    if (kind == TerrainToolKind::Splines) {
        EnterSplines();
    }

    if (wasSplines != (kind == TerrainToolKind::Splines)) {
        ResetPicked(); // Inspector가 보이는 것의 종류가 바뀌었다
    }

    if (const Optional<TerrainToolTargetType> type = TerrainTargetTypeOf(kind); type) {
        layerTarget_ = *type;
    }

    if (kind == TerrainToolKind::Mirror && MirrorPoint() == Optional<Vec2d>(Vec2d())) {
        PlaceMirrorPoint();
    } else if (kind == TerrainToolKind::CopyPaste) {
        (void)EnsureRegionPlaced();
    } else if (kind == TerrainToolKind::Resize) {
        PlaceResize();
    }

    ForgetAfterReading();
    RefreshLayerFiles();
    newNotice_ = {};
    resizeFailed_ = false;
    newLayers_->ForgetNotice();
    ForgetEditNotices();
    const Optional<TerrainToolPreferences::Values> values =
        UsesBrush() ? ReadValues() : Optional<TerrainToolPreferences::Values>();
    ShowToolDisplay(values ? &*values : nullptr);
    RefreshBrush();
}

Optional<TerrainToolPreferences::Values> TerrainEditMode::ReadValues() const noexcept {
    auto borrow = document_->Read();
    if (!borrow) {
        Log::Error(LogTerrainEditor, "The terrain tool settings could not be read: {Error}",
                   ErrorCodeName(borrow.Error()));
        return {};
    }

    auto settings = borrow.Value().Get();
    if (!settings) {
        Log::Error(LogTerrainEditor, "The terrain tool settings could not be read: {Error}",
                   ErrorCodeName(settings.Error()));
        return {};
    }

    const TerrainToolSettings& value = *settings.Value();
    return TerrainToolPreferences::Values{
        .material = value.material.asset,
        .brushComponentSize = value.brushComponentSize,
        .brushComponentIncludesBorder = value.brushComponentIncludesBorder,
        .brushTexture = value.brushTexture.asset,
        .brushImage = value.brushImage,
        .sculpt = value.sculpt,
        .paint = value.paint,
        .mirror = value.mirror,
        .region = value.region,
        .newRegionGridSize = value.newRegionGridSize,
        .resizeMode = value.resizeMode,
        .importTransform = value.importTransform,
        .alphamapType = value.alphamapType,
        .applyWithoutMovingSculpt = value.applyWithoutMovingSculpt,
        .applyWithoutMovingPaint = value.applyWithoutMovingPaint,
        .showsUnusedLayers = value.showsUnusedLayers,
        .splines = SplineOptions()};
}

TerrainEditBlock TerrainEditMode::ModeBlock() const noexcept {
    switch (modes_.Block()) {
    case editor::EditorModeBlock::NoLevel:
        return TerrainEditBlock::NoLevel;
    case editor::EditorModeBlock::Tryout:
        return TerrainEditBlock::Tryout;
    case editor::EditorModeBlock::None:
        break;
    }

    return TerrainEditBlock::None;
}

TerrainEditBlock TerrainEditMode::Block() const noexcept {
    if (const TerrainEditBlock mode = ModeBlock(); mode != TerrainEditBlock::None) {
        return mode;
    }

    if (kind_ == TerrainToolKind::New) {
        return TerrainEditBlock::None;
    }

    if (target_->Info() == nullptr) {
        return TerrainEditBlock::NoTerrain;
    }

    if (kind_ == TerrainToolKind::Select) {
        return TerrainEditBlock::None;
    }

    // 선택 영역은 지형 자료가 아니다. 주인이 없거나 layer가 잠겨도 칠한다.
    if (IsTerrainMaskTool(kind_)) {
        return ImageBlock();
    }

    if (const TerrainEditBlock owner = TerrainOwnerBlock(*target_);
        owner != TerrainEditBlock::None) {
        return owner;
    }

    if (kind_ == TerrainToolKind::Splines) {
        return TerrainSplineLayerBlock(*target_);
    }

    if (kind_ == TerrainToolKind::ScriptBrush) {
        return ScriptBrushBlock();
    }

    if (!UsesBrush()) {
        return TerrainEditBlock::None;
    }

    if (const TerrainEditBlock layer = LayerBlock(); layer != TerrainEditBlock::None) {
        return layer;
    }

    const TerrainEditBlock paint = PaintLayerBlock();
    return paint != TerrainEditBlock::None ? paint : ImageBlock();
}

TerrainEditBlock TerrainEditMode::ImageBlock() const noexcept {
    if (!TerrainStrokeBrush::UsesImage(BrushKind())) {
        return TerrainEditBlock::None;
    }

    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    return values && BrushImage(*values) ? TerrainEditBlock::None : TerrainEditBlock::NoBrushImage;
}

TerrainEditBlock TerrainEditMode::LayerBlock() const noexcept {
    return TerrainLayerBlock(*target_);
}

// --- 대상

const Guid& TerrainEditMode::TerrainGuid() const noexcept {
    return target_->TerrainGuid();
}

bool TerrainEditMode::SetTerrain(const Guid& terrainGuid) noexcept {
    const TerrainWorldSubsystem* subsystem = target_->Subsystem();
    if (subsystem == nullptr || subsystem->FindInfo(terrainGuid) == nullptr) {
        return false;
    }

    if (terrainGuid == target_->TerrainGuid()) {
        return true;
    }

    FinishPress();
    ClearBrush();
    ForgetEditNotices();
    ChangeTarget(terrainGuid);
    ShowPicked(false);
    RefreshBrush();
    modes_.RequestUpdate();
    return true;
}

Result<void> TerrainEditMode::CollectTerrains(Array<TerrainEditChoice>& out) const noexcept {
    return CollectTerrainChoices(target_->GetWorld(), out);
}

usize TerrainEditMode::SelectedComponentCount() const noexcept {
    const TerrainSelection* selection = target_->Selection();
    return selection != nullptr ? selection->ComponentCount() : 0;
}

bool TerrainEditMode::HasSelectedRegion() const noexcept {
    const TerrainSelection* selection = target_->Selection();
    return selection != nullptr && selection->HasAnyRegion();
}

void TerrainEditMode::ClearSelectedRegion() noexcept {
    if (!modes_.CanEdit()) {
        return;
    }

    FinishPress();
    if (auto cleared = TerrainRegionStep::Clear(*target_); !cleared) {
        Log::Warning(LogTerrainEditor, "The region selection could not be cleared: {Error}",
                     ErrorCodeName(cleared.Error()));
    }

    RefreshBrush();
    modes_.RequestUpdate();
}

bool TerrainEditMode::HasHolelessComponents() const noexcept {
    const TerrainInfo* info = target_->Info();
    if (info == nullptr) {
        return false;
    }

    // 에셋을 여는 동안 색인을 빌리지 않도록 먼저 모은다.
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        Log::Warning(LogTerrainEditor, "The terrain components could not be listed: {Error}",
                     ErrorCodeName(listed.Error()));
        return false;
    }

    return !service_.HoleMasks().CanShowHoles(target_->GetWorld(), components.View());
}

void TerrainEditMode::ClearComponentSelection() noexcept {
    if (!modes_.CanEdit()) {
        return;
    }

    FinishPress();
    if (auto cleared = TerrainSelectTool::Clear(*target_); !cleared) {
        Log::Warning(LogTerrainEditor, "The component selection could not be cleared: {Error}",
                     ErrorCodeName(cleared.Error()));
    }

    ShowPicked(false);
    // 기록이 없던 실패에도 패널이 지금 수를 보인다.
    modes_.RequestUpdate();
}

bool TerrainEditMode::ReadPicked(Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    const TerrainSelection* selection = target_->Selection();
    const bool isSplines = kind_ == TerrainToolKind::Splines;
    if (!isSplines && selection == nullptr) {
        return true;
    }

    auto read =
        isSplines ? splines_->Selection().CollectObjects(out) : selection->SelectedComponents(out);
    if (!read) {
        Log::Warning(LogTerrainEditor,
                     "The selected parts of the terrain could not be shown in the Inspector: "
                     "{Error}",
                     ErrorCodeName(read.Error()));
    }

    return read.IsOk();
}

void TerrainEditMode::NotePicked() noexcept {
    // 읽지 못하면 빈 목록이다. 다음에 바뀐 것으로 보고 보낸다.
    (void)ReadPicked(noted_);
    notedTerrain_ = target_->TerrainGuid();
}

void TerrainEditMode::ResetPicked() noexcept {
    NotePicked();
    if (isInspecting_) {
        isInspecting_ = false;
        services_->levels->RequestInspect({});
    }
}

void TerrainEditMode::ShowPicked(bool isPicked) noexcept {
    // 다른 지형으로 옮긴 것은 고른 것이 아니다. 앞 지형의 것을 거두기만 한다.
    if (!isPicked && !(notedTerrain_ == target_->TerrainGuid())) {
        ResetPicked();
        return;
    }

    Array<ObjectHandle> selected(TerrainAllocator());
    if (!ReadPicked(selected)) {
        return;
    }

    bool isSame = selected.Size() == noted_.Size();
    for (usize index = 0; isSame && index < selected.Size(); ++index) {
        isSame = selected[index] == noted_[index];
    }

    if (isSame && !isPicked) {
        return;
    }

    noted_ = Move(selected);
    notedTerrain_ = target_->TerrainGuid();
    if (noted_.IsEmpty() && !isInspecting_) {
        return;
    }

    isInspecting_ = !noted_.IsEmpty();
    services_->levels->RequestInspect(noted_.View());
}

Guid TerrainEditMode::TerrainGuidOf(ObjectHandle actor) const noexcept {
    // 지형이 아니거나 사라진 Actor면 실패한다.
    const auto guid = target_->GetWorld().With<TerrainProxy>(
        actor, [](TerrainProxy& proxy) noexcept { return proxy.terrainGuid; });
    return guid ? guid.Value() : Guid{};
}

ObjectHandle TerrainEditMode::SelectedTerrainActor() const noexcept {
    const Span<const ObjectHandle> selected = levelDocument_->Selection().Elements();
    for (usize index = selected.Size(); index > 0; --index) {
        if (!(TerrainGuidOf(selected[index - 1]) == Guid{})) {
            return selected[index - 1];
        }
    }

    return {};
}

void TerrainEditMode::SelectOnly(ObjectHandle actor) noexcept {
    const Span<const ObjectHandle> wanted(&actor, actor.IsNull() ? 0 : 1);
    if (auto changed = levelDocument_->Selection().Apply(
            {.mode = editor::SelectionMode::Replace, .handles = wanted});
        !changed) {
        Log::Warning(LogTerrainEditor, "The terrain mode could not change the selection: {Error}",
                     ErrorCodeName(changed.Error()));
    }
}

Guid TerrainEditMode::TakeNewTerrain() noexcept {
    const TerrainWorldSubsystem* subsystem = target_->Subsystem();
    const usize count = subsystem != nullptr ? subsystem->InfoCount() : 0;
    Guid found{};
    for (usize index = 0; index < count; ++index) {
        const Guid& guid = subsystem->InfoAt(index).TerrainGuid();
        bool isKnown = false;
        for (const Guid& known : known_) {
            isKnown = isKnown || known == guid;
        }

        if (!isKnown) {
            found = guid;
        }
    }

    known_.Clear();
    for (usize index = 0; index < count; ++index) {
        if (auto added = known_.TryPushBack(subsystem->InfoAt(index).TerrainGuid()); !added) {
            Log::Error(LogTerrainEditor,
                       "The terrain mode could not remember the terrains: {Error}",
                       ErrorCodeName(added.Error()));
            break;
        }
    }

    return found;
}

void TerrainEditMode::ChangeTarget(const Guid& terrainGuid) noexcept {
    const bool isChanged = !(terrainGuid == target_->TerrainGuid());
    if (isChanged) {
        pickedFlatten_ = {};
        flattenCenter_ = {};
        direction_.ForgetPosition();
        resizeFailed_ = false;
        ramp_->Clear();
        mirror_->End();
        region_->End();
        EndTransfer();
        regionFile_.Forget();
        ForgetOtherSplines(terrainGuid);
    }

    target_->SetTerrain(terrainGuid);
    if (isChanged) {
        PlaceMirrorPoint();
        PlaceImport();
        // 복사본이 있으면 상자를 그대로 둔다. 다른 지형에 붙이려는 것이다.
        if (!clip_) {
            ResetRegion();
        }

        if (kind_ == TerrainToolKind::Resize) {
            PlaceResize();
        }

        if (kind_ == TerrainToolKind::Splines) {
            ShowSplines();
        }

        // 칠 layer가 다른 지형이면 여는 파일도 다르다.
        RefreshLayerFiles();
    }
}

void TerrainEditMode::RefreshTarget() noexcept {
    const TerrainWorldSubsystem* subsystem = target_->Subsystem();
    const Guid appeared = TakeNewTerrain();
    const bool isPicking = isSelectionStale_;
    isSelectionStale_ = false;
    if (kind_ == TerrainToolKind::New && !(appeared == Guid{})) {
        ChangeTarget(appeared);
        ChangeTool(TerrainToolKind::Select);
        return;
    }

    if (isPicking || target_->Info() == nullptr) {
        const Guid picked = TerrainGuidOf(SelectedTerrainActor());
        if (subsystem != nullptr && subsystem->FindInfo(picked) != nullptr) {
            ChangeTarget(picked);
        } else if (target_->Info() == nullptr && !(appeared == Guid{})) {
            // 크기를 바꾼 것을 되돌리거나 다시 했다. 대상이 다른 지형으로 바뀌었다.
            ChangeTarget(appeared);
        } else if (target_->Info() == nullptr) {
            ChangeTarget(subsystem != nullptr && subsystem->InfoCount() > 0
                             ? subsystem->InfoAt(0).TerrainGuid()
                             : Guid{});
        }
    }

    if (target_->Info() == nullptr && kind_ != TerrainToolKind::New) {
        ChangeTool(TerrainToolKind::New);
    }
}

// --- 알림

void TerrainEditMode::SettingsListener::OnRevisionChanged(const editor::EditDocument& document,
                                                          uint64 revision) noexcept {
    (void)document;
    (void)revision;
    // 패널이 끄는 값도 새 지형 미리보기에 바로 보인다.
    mode_.modes_.RequestUpdate();
}

void TerrainEditMode::OnTransactionEvent(const editor::TransactionEvent& event) noexcept {
    // Tryout이 시작하면서 끌던 편집을 취소했을 수 있다(취소하지 못한 것은 확정된다). 다음 Tick이
    // 누름을 끝낸다.
    if (event.kind == editor::TransactionEventKind::Canceled ||
        event.kind == editor::TransactionEventKind::Finalized) {
        stroke_->OnTransactionEnded(event.id);
        brush_->OnTransactionEnded(event.id);
        editLayers_->OnTransactionEnded(event.id);
    }

    // 되돌린 가져오기를 했다고 보이지 않는다.
    if (event.kind == editor::TransactionEventKind::UndoApplied ||
        event.kind == editor::TransactionEventKind::RedoApplied) {
        transferNotice_ = {};
        // 끌던 사본이 낡았다. 놓아도 쓸 수 없다.
        stopsSplineDrag_ = IsDraggingSpline();
    }

    OnHistoryEvent(event.kind);
}

void TerrainEditMode::OnHistoryEvent(editor::TransactionEventKind kind) noexcept {
    switch (kind) {
    case editor::TransactionEventKind::Finalized:
    case editor::TransactionEventKind::Canceled:
    case editor::TransactionEventKind::UndoApplied:
    case editor::TransactionEventKind::RedoApplied:
    case editor::TransactionEventKind::Unrecorded:
        // 적용하는 도중일 수 있어 여기서는 World를 읽지 않는다.
        target_->InvalidateCandidates();
        MarkStale();
        break;
    case editor::TransactionEventKind::Started:
    case editor::TransactionEventKind::HistoryChanged:
    case editor::TransactionEventKind::StepRecorded:
        break;
    }
}

void TerrainEditMode::OnSelectionChanged(const editor::SelectionSet& selection,
                                         const editor::SelectionEvent& event) noexcept {
    (void)selection;
    (void)event;
    isSelectionStale_ = true;
    MarkStale();
}

void TerrainEditMode::MarkStale() noexcept {
    isStale_ = true;
    modes_.RequestUpdate();
}

// --- 패널

Result<SharedPtr<ui::Element>>
TerrainEditMode::MakePanel(const editor::PanelContext& context) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto* inspector = context.modules != nullptr
                          ? context.modules->Find<editor::InspectorModuleApi>(
                                editor::InspectorModuleApi::ModuleName)
                          : nullptr;
    if (inspector == nullptr) {
        Log::Error(LogTerrainEditor,
                   "The terrain panel needs the Inspector module, which is not loaded");
        return Made::Failure(ErrorCode::NotReady);
    }

    auto panel = SharedPtr<TerrainEditorPanel>::TryMake(context.allocator, context.allocator,
                                                        context.shaper);
    if (!panel) {
        return Made::Failure(panel.Error());
    }

    auto built = panel.Value()->Initialize({.mode = this,
                                            .modes = &modes_,
                                            .formats = &service_.FileFormats(),
                                            .editors = &inspector->ValueEditors(),
                                            .assets = TerrainEditorPanel::AssetsOf(context)});
    return built ? Made::Success(panel.Value()) : Made::Failure(built.Error());
}

// --- 등록

Result<editor::EditorModeToken> RegisterTerrainEditMode(editor::EditorModeManager& modes,
                                                        TerrainEditorWorldService& service,
                                                        ModuleLease lease) noexcept {
    const auto make =
        [&modes, &service](Allocator& allocator) noexcept -> Result<UniquePtr<editor::EditorMode>> {
        using Made = Result<UniquePtr<editor::EditorMode>>;
        auto prompter = UniquePtr<TerrainEditDialogPrompter>::TryMake(allocator, allocator);
        if (!prompter) {
            return Made::Failure(prompter.Error());
        }

        const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                    .writeClipboardText = &platform::WriteClipboardText};
        auto mode = UniquePtr<TerrainEditMode>::TryMake(allocator, allocator, service, modes,
                                                        Move(prompter.Value()), platform);
        if (!mode) {
            return Made::Failure(mode.Error());
        }

        return Made::Success(Move(mode.Value()));
    };

    return modes.Register(
        {.id = TerrainEditMode::Id,
         .displayName = Text(TerrainModeName),
         .icon = TerrainModeIcon,
         .command = TerrainModeCommand,
         .order = TerrainEditMode::Order,
         .make = Delegate<Result<UniquePtr<editor::EditorMode>>(Allocator&)>::CreateLambda(make),
         .lease = Move(lease)});
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
