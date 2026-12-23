// 지형 편집 모드의 켜고 끄기, 도구와 대상(Docs/Design/Terrain 7.9.4절). 입력과 표시는
// TerrainEditModeInput.cpp다.
#include "TerrainEditMode.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainNewCreate.h"
#include "../Panel/TerrainEditorPanel.h"
#include "TerrainEditCommands.h"
#include "TerrainEditDialogPrompter.h"

#include <AssetDatabase/AssetService.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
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
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainSelection.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainImportSizing.h>
#include <UiFramework/Application/Commands.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView TerrainFitTitle("Fit New Terrain To Data");
constexpr Guid TerrainModeCommand{TerrainEditCommandDomain, 100};
constexpr TextLiteral TerrainModeName = Loc("TerrainEditor.Mode.Name", "Terrain");
constexpr ui::VectorImageKey TerrainModeIcon = ui::VectorImageKey::FromPath("Terrain/Mode");

} // namespace

TerrainEditMode::TerrainEditMode(Allocator& allocator, TerrainEditorWorldService& service,
                                 editor::EditorModeManager& modes,
                                 UniquePtr<TerrainEditPrompter> prompter) noexcept
    : allocator_(allocator), service_(service), modes_(modes), prompter_(Move(prompter)),
      reader_(platform::PhysicalFileSystem()) {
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
    const AssetIndex* index = services.assets != nullptr && services.assets->IsOpen()
                                  ? &services.assets->Service().Index()
                                  : nullptr;
    auto preferences = UniquePtr<TerrainToolPreferences>::TryMake(
        allocator_, services.settings, platform::PhysicalFileSystem(), index);
    if (!preferences) {
        return Result<void>::Failure(preferences.Error());
    }

    auto document = UniquePtr<TerrainToolDocument>::TryMake(allocator_, allocator_);
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    preferences_ = Move(preferences.Value());
    const TerrainToolPreferences::Values stored = preferences_->Load();
    const auto fill = [&stored](TerrainToolSettings& settings) noexcept {
        settings.material.asset = stored.material;
        settings.brushComponentSize = stored.brushComponentSize;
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
    auto newTool = UniquePtr<TerrainNewTool>::TryMake(allocator_, *document_);
    if (!newTool) {
        return Result<void>::Failure(newTool.Error());
    }

    new_ = Move(newTool.Value());
    auto stroke = UniquePtr<TerrainToolStroke>::TryMake(allocator_, *target_);
    if (!stroke) {
        return Result<void>::Failure(stroke.Error());
    }

    stroke_ = Move(stroke.Value());
    levelDocument_ = &level;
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
    ChangeTool(kind_);
    // 켤 때는 보내지 않는다. Inspector는 레벨 선택인 지형 Actor를 보인다.
    NoteSelectedComponents();
    if (TerrainEditorWorldService::FollowsViewMode(world)) {
        view_.Enter();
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
    return Result<void>::Success();
}

void TerrainEditMode::Exit() noexcept {
    FinishPress();
    if (const Optional<TerrainToolPreferences::Values> values = ReadValues(); values) {
        // 실패는 Save가 로그로 남긴다. 모드는 그대로 끝난다.
        (void)preferences_->Save(*values);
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
    if (target_) {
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
    stroke_.Reset();
    new_.Reset();
    target_.Reset();
    document_.Reset();
    preferences_.Reset();

    press_ = Press::None;
    ForgetHover();
    reader_.Clear();
    isChoosingImport_ = false;
    isCreatingAfterRead_ = false;
    newNotice_ = TerrainNewNotice::None;
    known_.Clear();
    noted_.Clear();
    notedTerrain_ = Guid{};
    isInspecting_ = false;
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
    const auto map = [&](const Guid& id, const auto& run, bool repeat) noexcept {
        if (mapped) {
            mapped = list.Value()->Map(id, {.execute = Delegate<void()>::CreateLambda(run),
                                            .canExecute = Delegate<bool()>::CreateLambda(
                                                [this]() noexcept { return modes_.CanEdit(); }),
                                            .repeat = repeat});
        }
    };
    map(TerrainPreviousToolCommand, [this]() noexcept { StepTool(-1); }, false);
    map(TerrainNextToolCommand, [this]() noexcept { StepTool(1); }, false);
    map(TerrainDecreaseBrushSizeCommand, [this]() noexcept { StepBrushSize(-1); }, true);
    map(TerrainIncreaseBrushSizeCommand, [this]() noexcept { StepBrushSize(1); }, true);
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
    const int32 last = static_cast<int32>(TerrainToolKindCount) - 1;
    const int32 next = math::Clamp(static_cast<int32>(kind_) + step, 0, last);
    (void)SetTool(static_cast<TerrainToolKind>(next));
}

void TerrainEditMode::ChangeTool(TerrainToolKind kind) noexcept {
    ClearBrush();
    kind_ = kind;
    isCreatingAfterRead_ = false;
    newNotice_ = TerrainNewNotice::None;
    const TerrainTool* tool = ActiveTool();
    if (TerrainWorldDisplay* display = target_->Display(); display != nullptr) {
        display->SetToolDisplay(tool != nullptr ? tool->Display() : TerrainToolDisplay{});
    }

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

    return TerrainToolPreferences::Values{.material = settings.Value()->material.asset,
                                          .brushComponentSize =
                                              settings.Value()->brushComponentSize};
}

int32 TerrainEditMode::BrushSize() const noexcept {
    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    return values ? values->brushComponentSize : TerrainToolSettings::MinBrushComponentSize;
}

void TerrainEditMode::StepBrushSize(int32 step) noexcept {
    // 끝에 닿은 채 누르고 있는 key가 빈 편집을 쌓지 않게 한다.
    const int32 now = BrushSize();
    const int32 next = math::Clamp(now + step, TerrainToolSettings::MinBrushComponentSize,
                                   TerrainToolSettings::MaxBrushComponentSize);
    if (next != now) {
        // 실패는 문서가 로그로 남긴다. 바뀌면 문서의 알림이 붓을 다시 보게 한다.
        (void)document_->SetBrushComponentSize(next);
    }
}

TerrainEditBlock TerrainEditMode::Block() const noexcept {
    switch (modes_.Block()) {
    case editor::EditorModeBlock::NoLevel:
        return TerrainEditBlock::NoLevel;
    case editor::EditorModeBlock::Tryout:
        return TerrainEditBlock::Tryout;
    case editor::EditorModeBlock::None:
        break;
    }

    if (kind_ == TerrainToolKind::New) {
        return TerrainEditBlock::None;
    }

    if (target_->Info() == nullptr) {
        return TerrainEditBlock::NoTerrain;
    }

    const bool changes = kind_ == TerrainToolKind::Add || kind_ == TerrainToolKind::Delete;
    return changes && !target_->HasOwner() ? TerrainEditBlock::NoOwner : TerrainEditBlock::None;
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
    target_->SetTerrain(terrainGuid);
    ShowSelectedComponents(false);
    RefreshBrush();
    modes_.RequestUpdate();
    return true;
}

Result<void> TerrainEditMode::CollectTerrains(Array<TerrainEditChoice>& out) const noexcept {
    out.Clear();
    const TerrainWorldSubsystem* subsystem = target_->Subsystem();
    const usize count = subsystem != nullptr ? subsystem->InfoCount() : 0;
    for (usize index = 0; index < count; ++index) {
        const TerrainInfo& info = subsystem->InfoAt(index);
        TerrainEditChoice choice;
        choice.terrainGuid = info.TerrainGuid();
        const ObjectHandle actor = !info.Owner().IsNull()   ? info.Owner()
                                   : info.RegionCount() > 0 ? info.RegionAt(0)
                                                            : ObjectHandle{};
        // 사라지는 중인 Actor면 label이 비어 있다.
        auto copied = Result<void>::Success();
        (void)target_->GetWorld().With<TerrainProxy>(actor, [&](TerrainProxy& proxy) noexcept {
            copied = choice.label.TryAssign(proxy.Label());
            return true;
        });
        if (copied) {
            copied = out.TryPushBack(Move(choice));
        }

        if (!copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

usize TerrainEditMode::SelectedComponentCount() const noexcept {
    const TerrainSelection* selection = target_->Selection();
    return selection != nullptr ? selection->ComponentCount() : 0;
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

    ShowSelectedComponents(false);
    // 기록이 없던 실패에도 패널이 지금 수를 보인다.
    modes_.RequestUpdate();
}

bool TerrainEditMode::ReadSelectedComponents(Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    const TerrainSelection* selection = target_->Selection();
    if (selection == nullptr) {
        return true;
    }

    auto read = selection->SelectedComponents(out);
    if (!read) {
        Log::Warning(LogTerrainEditor,
                     "The selected terrain components could not be shown in the Inspector: {Error}",
                     ErrorCodeName(read.Error()));
    }

    return read.IsOk();
}

void TerrainEditMode::NoteSelectedComponents() noexcept {
    // 읽지 못하면 빈 목록이다. 다음에 바뀐 것으로 보고 보낸다.
    (void)ReadSelectedComponents(noted_);
    notedTerrain_ = target_->TerrainGuid();
}

void TerrainEditMode::ShowSelectedComponents(bool isPicked) noexcept {
    // 다른 지형으로 옮긴 것은 고른 것이 아니다. 앞 지형의 것을 거두기만 한다.
    if (!isPicked && !(notedTerrain_ == target_->TerrainGuid())) {
        NoteSelectedComponents();
        if (isInspecting_) {
            isInspecting_ = false;
            services_->levels->RequestInspect({});
        }

        return;
    }

    Array<ObjectHandle> selected(TerrainAllocator());
    if (!ReadSelectedComponents(selected)) {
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

void TerrainEditMode::RefreshTarget() noexcept {
    const TerrainWorldSubsystem* subsystem = target_->Subsystem();
    const Guid appeared = TakeNewTerrain();
    const bool isPicking = isSelectionStale_;
    isSelectionStale_ = false;
    if (kind_ == TerrainToolKind::New && !(appeared == Guid{})) {
        target_->SetTerrain(appeared);
        ChangeTool(TerrainToolKind::Select);
        return;
    }

    if (isPicking || target_->Info() == nullptr) {
        const Guid picked = TerrainGuidOf(SelectedTerrainActor());
        if (subsystem != nullptr && subsystem->FindInfo(picked) != nullptr) {
            target_->SetTerrain(picked);
        } else if (target_->Info() == nullptr) {
            target_->SetTerrain(subsystem != nullptr && subsystem->InfoCount() > 0
                                    ? subsystem->InfoAt(0).TerrainGuid()
                                    : Guid{});
        }
    }

    if (target_->Info() == nullptr && kind_ != TerrainToolKind::New) {
        ChangeTool(TerrainToolKind::New);
    }
}

// --- 가져오기

void TerrainEditMode::StartReading(StringView path, bool flipY,
                                   const TerrainFileSize& size) noexcept {
    if (path.IsEmpty()) {
        reader_.Clear();
        return;
    }

    if (auto started = reader_.Start(path, flipY, service_.FileFormats().FindHeight(path), size);
        !started) {
        Log::Error(LogTerrainEditor, "Reading the heightmap file {File} could not start: {Error}",
                   path, ErrorCodeName(started.Error()));
    }
}

void TerrainEditMode::ChooseImportFile(StringView file, bool flipY) noexcept {
    // file은 버릴 결과나 설정의 것일 수 있다.
    String path(allocator_);
    if (auto copied = path.TryAssign(file); !copied) {
        Log::Error(LogTerrainEditor, "The heightmap file {File} could not be chosen: {Error}", file,
                   ErrorCodeName(copied.Error()));
        return;
    }

    KeepImportFolder(path.View());
    newNotice_ = TerrainNewNotice::None;
    isCreatingAfterRead_ = false;
    StartReading(path.View(), flipY);
    isChoosingImport_ = reader_.IsReading();
    if (!isChoosingImport_) {
        // 비웠거나 시작하지 못했다. 실패는 문서가 로그로 남긴다.
        (void)document_->SetImport(path.View(), flipY, nullptr);
    }

    modes_.RequestUpdate();
}

void TerrainEditMode::KeepImportFolder(StringView path) noexcept {
    const auto folder = Path::Directory(path);
    if (!folder || folder.Value().IsEmpty()) {
        return;
    }

    if (auto kept = importFolder_.TryAssign(folder.Value()); !kept) {
        Log::Warning(LogTerrainEditor, "The last heightmap folder could not be kept: {Error}",
                     ErrorCodeName(kept.Error()));
    }
}

void TerrainEditMode::ChooseImportSize(const TerrainFileSize& size) noexcept {
    const TerrainHeightReading* reading = reader_.Reading();
    if (reading == nullptr || reading->report.IsError() || reading->size == size) {
        return;
    }

    // 읽기를 시작하면 reading이 사라진다. size도 그 안의 것일 수 있다.
    const TerrainFileSize wanted = size;
    const bool flipY = reading->flipY;
    String path(allocator_);
    if (auto copied = path.TryAssign(reading->path.View()); !copied) {
        Log::Error(LogTerrainEditor, "The heightmap resolution could not be chosen: {Error}",
                   ErrorCodeName(copied.Error()));
        return;
    }

    newNotice_ = TerrainNewNotice::None;
    isCreatingAfterRead_ = false;
    StartReading(path.View(), flipY, wanted);
    isChoosingImport_ = reader_.IsReading();
    modes_.RequestUpdate();
}

void TerrainEditMode::UpdateImport() noexcept {
    // 끌기(테두리, gizmo, 패널의 값) 안에서 바꾸면 그 undo에 섞이고, 끌기의 다음 걸음이 새 크기를
    // 덮어쓴다.
    if (document_->History().IsOpen() || !reader_.Update()) {
        return;
    }

    if (isCreatingAfterRead_) {
        isCreatingAfterRead_ = false;
        FinishRereading();
        return;
    }

    // 패널이 읽은 결과를 보인다.
    modes_.RequestUpdate();
    const TerrainHeightReading* reading = reader_.Reading();
    const bool isChoosing = isChoosingImport_;
    isChoosingImport_ = false;
    if (!isChoosing || reading == nullptr) {
        return;
    }

    const Optional<TerrainSizing> sizing = ChooseImportSizing(*reading);
    // 실패는 문서가 로그로 남긴다.
    (void)document_->SetImport(reading->path.View(), reading->flipY, sizing ? &*sizing : nullptr);
}

Optional<TerrainSizing>
TerrainEditMode::ChooseImportSizing(const TerrainHeightReading& reading) const noexcept {
    if (reading.report.IsError()) {
        return {};
    }

    auto borrow = document_->Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    return settings ? Optional<TerrainSizing>(
                          TerrainImportSizing::Choose(reading.size, settings.Value()->Sizing()))
                    : Optional<TerrainSizing>();
}

void TerrainEditMode::RefreshImport() noexcept {
    if (isChoosingImport_) {
        return;
    }

    String path(allocator_);
    bool flipY = false;
    {
        auto borrow = document_->Read();
        if (!borrow) {
            return;
        }

        auto settings = borrow.Value().Get();
        if (!settings) {
            return;
        }

        const StringView file = settings.Value()->heightmapFile.View();
        flipY = settings.Value()->flipYAxis;
        if (file.IsEmpty()) {
            reader_.Clear();
            return;
        }

        if (reader_.IsFor(file, flipY)) {
            return;
        }

        if (auto copied = path.TryAssign(file); !copied) {
            Log::Error(LogTerrainEditor, "The heightmap file could not be read again: {Error}",
                       ErrorCodeName(copied.Error()));
            return;
        }
    }

    // 다시 읽던 파일이 아니다(undo가 경로를 바꿨다).
    isCreatingAfterRead_ = false;
    StartReading(path.View(), flipY);
}

// --- 새 지형 만들기

void TerrainEditMode::SetImporting(bool importing) noexcept {
    if (isImporting_ == importing) {
        return;
    }

    isImporting_ = importing;
    isCreatingAfterRead_ = false;
    newNotice_ = TerrainNewNotice::None;
    modes_.RequestUpdate();
}

bool TerrainEditMode::CanCreateNewTerrain() const noexcept {
    if (kind_ != TerrainToolKind::New || !modes_.CanEdit() || document_->History().IsOpen()) {
        return false;
    }

    const TerrainHeightReading* reading = reader_.Reading();
    return !isImporting_ || (reading != nullptr && !reading->report.IsError());
}

void TerrainEditMode::CreateNewTerrain() noexcept {
    if (!CanCreateNewTerrain()) {
        return;
    }

    newNotice_ = TerrainNewNotice::None;
    const TerrainHeightReading* reading = isImporting_ ? reader_.Reading() : nullptr;
    if (reading == nullptr || !reading->file.HasChanged(platform::PhysicalFileSystem())) {
        CreateNow(reading);
        return;
    }

    // 읽기를 시작하면 reading이 사라진다.
    String path(allocator_);
    if (auto copied = path.TryAssign(reading->path.View()); !copied) {
        Log::Error(LogTerrainEditor, "The changed heightmap file could not be read again: {Error}",
                   ErrorCodeName(copied.Error()));
        newNotice_ = TerrainNewNotice::CreateFailed;
        modes_.RequestUpdate();
        return;
    }

    rereadSize_ = reading->size;
    StartReading(path.View(), reading->flipY, rereadSize_);
    isCreatingAfterRead_ = reader_.IsReading();
    newNotice_ = isCreatingAfterRead_ ? TerrainNewNotice::None : TerrainNewNotice::CreateFailed;
    modes_.RequestUpdate();
}

void TerrainEditMode::FinishRereading() noexcept {
    modes_.RequestUpdate();
    const TerrainHeightReading* reading = reader_.Reading();
    if (reading == nullptr || reading->report.IsError()) {
        // 파일 줄이 까닭을 보인다.
        return;
    }

    if (reading->size == rereadSize_) {
        // 읽는 동안 Tryout이 시작했으면 만들지 않는다.
        if (CanCreateNewTerrain()) {
            CreateNow(reading);
        }

        return;
    }

    newNotice_ = TerrainNewNotice::FileSizeChanged;
    const Optional<TerrainSizing> sizing = ChooseImportSizing(*reading);
    // 실패는 문서가 로그로 남긴다.
    (void)document_->SetImport(reading->path.View(), reading->flipY, sizing ? &*sizing : nullptr);
}

void TerrainEditMode::CreateNow(const TerrainHeightReading* reading) noexcept {
    Optional<TerrainCreateParams> params;
    if (auto borrow = document_->Read()) {
        if (auto settings = borrow.Value().Get()) {
            params = TerrainNewCreate::MakeParams(*settings.Value());
        }
    }

    if (!params) {
        Log::Error(LogTerrainEditor, "The terrain tool settings could not be read");
        newNotice_ = TerrainNewNotice::CreateFailed;
        modes_.RequestUpdate();
        return;
    }

    FinishPress();
    params->level = services_->levels->Level();
    auto created = TerrainNewCreate::Run(*target_, service_, *params, reading);
    if (!created) {
        Log::Error(LogTerrainEditor, "The terrain could not be created: {Error}",
                   ErrorCodeName(created.Error()));
        newNotice_ = TerrainNewNotice::CreateFailed;
        modes_.RequestUpdate();
        return;
    }

    // 색인에 새로 생긴 지형이 대상이 되고 도구가 Select로 바뀐다.
    SelectOnly(created.Value());
    RefreshTarget();
    modes_.RequestUpdate();
}

void TerrainEditMode::FitToImport() noexcept {
    const TerrainHeightReading* reading = reader_.Reading();
    const Optional<TerrainSizing> sizing =
        reading != nullptr ? ChooseImportSizing(*reading) : Optional<TerrainSizing>();
    if (sizing) {
        // 실패는 문서가 로그로 남긴다.
        (void)document_->SetSizing(*sizing, TerrainFitTitle);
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
                                            .assets = {.assets = context.assets,
                                                       .browsing = context.assetBrowsing,
                                                       .kinds = context.kinds}});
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

        auto mode = UniquePtr<TerrainEditMode>::TryMake(allocator, allocator, service, modes,
                                                        Move(prompter.Value()));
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
