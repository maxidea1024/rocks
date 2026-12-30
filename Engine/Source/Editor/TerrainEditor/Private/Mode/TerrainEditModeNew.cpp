// 지형 편집 모드의 가져오기와 새 지형 만들기(Docs/Design/Terrain 7.9.5절과 7.9.6절).
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/TerrainNewLayer.h"
#include "../Layers/TerrainNewLayerEditing.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainNewCreate.h"
#include "../Tools/TerrainNewCreateInput.h"
#include "../Tools/TerrainNewCreateLayer.h"
#include "TerrainEditText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Platform/File.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainImportSizing.h>
#include <TerrainTools/World/TerrainTargetLayerRefusal.h>

namespace rocks {

namespace {

constexpr StringView TerrainFitTitle("Fit New Terrain To Data");

// 두 layer가 같은 layer info를 쓰는지다. 넣은 뒤에 에셋 안의 이름을 바꾸면 그럴 수 있다.
bool NewSharesLayerInfo(Span<const TerrainNewCreateLayer> layers) noexcept {
    for (usize index = 0; index < layers.Size(); ++index) {
        for (usize other = 0; !layers[index].layerInfo.IsNull() && other < index; ++other) {
            if (layers[other].layerInfo == layers[index].layerInfo) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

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
    newNotice_ = {};
    newLayers_->ForgetNotice();
    transferNotice_ = {};
    StopPendingHeights();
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
    if (reading == nullptr || reading->report.IsError() || reading->image.size == size) {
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

    newNotice_ = {};
    newLayers_->ForgetNotice();
    transferNotice_ = {};
    StopPendingHeights();
    StartReading(path.View(), flipY, wanted);
    isChoosingImport_ = reader_.IsReading();
    modes_.RequestUpdate();
}

void TerrainEditMode::UpdateImport() noexcept {
    if (HasChangedPackages()) {
        RefreshLayerFiles();
        modes_.RequestUpdate();
    }

    // 끌기(테두리, gizmo, 패널의 값) 안에서 바꾸면 그 undo에 섞이고, 끌기의 다음 걸음이 새 크기를
    // 덮어쓴다.
    if (document_->History().IsOpen()) {
        return;
    }

    const bool isHeightDone = reader_.Update();
    const bool isWeightDone = weights_.Update();
    if (!isHeightDone && !isWeightDone) {
        return;
    }

    // 패널이 읽은 결과를 보인다.
    modes_.RequestUpdate();
    if (isHeightDone) {
        FinishChoosing();
    }

    if (afterReading_ != TerrainAfterReading::None && !IsReadingPending()) {
        FinishReading();
    }
}

void TerrainEditMode::FinishChoosing() noexcept {
    const TerrainHeightReading* reading = reader_.Reading();
    const bool isChoosing = isChoosingImport_;
    isChoosingImport_ = false;
    if (!isChoosing || reading == nullptr) {
        return;
    }

    // 다른 도구에서는 새 지형의 크기를 바꾸지 않는다.
    const Optional<TerrainSizing> sizing =
        kind_ == TerrainToolKind::New ? ChooseImportSizing(*reading) : Optional<TerrainSizing>();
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
    return settings ? Optional<TerrainSizing>(TerrainImportSizing::Choose(
                          reading.image.size, settings.Value()->Sizing()))
                    : Optional<TerrainSizing>();
}

void TerrainEditMode::ForgetAfterReading() noexcept {
    afterReading_ = TerrainAfterReading::None;
    pending_ = {};
    pendingPlacement_ = {};
    pendingPlan_ = {};
    weights_.Unload();
}

void TerrainEditMode::StopPendingHeights() noexcept {
    // 높이 파일을 쓰지 않는 가져오기는 그대로 간다.
    if (afterReading_ == TerrainAfterReading::None || !pending_.usesHeightmap) {
        return;
    }

    const TerrainAfterReading next = afterReading_;
    ForgetAfterReading();
    NoteReading(next, ui::NoticeKind::Warning, TerrainImportChangedText());
}

void TerrainEditMode::NoteReading(TerrainAfterReading next, ui::NoticeKind kind,
                                  Text&& message) noexcept {
    (next == TerrainAfterReading::Create ? newNotice_ : transferNotice_) =
        TerrainEditNotice{.kind = kind, .message = Move(message)};
    modes_.RequestUpdate();
}

void TerrainEditMode::RefreshImport() noexcept {
    RefreshHeightmap();
    RefreshLayerFiles();
}

void TerrainEditMode::RefreshHeightmap() noexcept {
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
            StopPendingHeights();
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
    StopPendingHeights();
    StartReading(path.View(), flipY);
}

// --- 새 지형 만들기

void TerrainEditMode::SetImporting(bool importing) noexcept {
    if (isImporting_ == importing) {
        return;
    }

    isImporting_ = importing;
    ForgetAfterReading();
    RefreshLayerFiles();
    newNotice_ = {};
    newLayers_->ForgetNotice();
    modes_.RequestUpdate();
}

Optional<TerrainEditNotice> TerrainEditMode::NewNotice() const noexcept {
    if (afterReading_ == TerrainAfterReading::Create) {
        return TerrainEditNotice{.kind = ui::NoticeKind::Info, .message = TerrainReadingText()};
    }

    const auto show = [](ui::NoticeKind kind, const Text& message) noexcept {
        return Optional<TerrainEditNotice>(
            TerrainEditNotice{.kind = kind, .message = message.Clone()});
    };
    if (newNotice_) {
        return show(newNotice_->kind, newNotice_->message);
    }

    if (kind_ != TerrainToolKind::New) {
        return {};
    }

    if (const Optional<TerrainEditNotice>& notice = newLayers_->Notice()) {
        return show(notice->kind, notice->message);
    }

    if (isImporting_) {
        if (const TerrainFileReport* warning = ImportWarning(ReadFiles())) {
            return show(ui::NoticeKind::Warning, warning->message);
        }
    }

    return {};
}

bool TerrainEditMode::CanCreateNewTerrain() const noexcept {
    if (kind_ != TerrainToolKind::New || afterReading_ == TerrainAfterReading::Create ||
        !modes_.CanEdit() || document_->History().IsOpen()) {
        return false;
    }

    if (!isImporting_) {
        return true;
    }

    const TerrainTransferSelection selection = ReadFiles();
    const Optional<TerrainFileSize> size = ImportSize(selection);
    return size && AreLayersReady(selection, *size);
}

void TerrainEditMode::CreateNewTerrain() noexcept {
    if (!CanCreateNewTerrain()) {
        return;
    }

    newNotice_ = {};
    newLayers_->ForgetNotice();
    modes_.RequestUpdate();
    if (!isImporting_) {
        CreateNow(false);
        return;
    }

    if (auto started = StartPending(ReadFiles(), TerrainAfterReading::Create); !started) {
        Log::Error(LogTerrainEditor, "The files of the new terrain could not be read: {Error}",
                   ErrorCodeName(started.Error()));
        ForgetAfterReading();
        NoteReading(TerrainAfterReading::Create, ui::NoticeKind::Error, TerrainNewFailedText());
    }
}

Result<void> TerrainEditMode::ReadCreatePlan(TerrainNewCreatePlan& out) const noexcept {
    out = {};
    {
        auto borrow = document_->Read();
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        if (!settings) {
            return Result<void>::Failure(settings.Error());
        }

        out.params = TerrainNewCreate::MakeParams(*settings.Value());
        out.params.gridSizeInComponents =
            IsStreamingLevel() ? settings.Value()->newRegionGridSize : 0;
        out.alphamapType = settings.Value()->alphamapType;
    }

    return newLayers_->Collect(out.rows);
}

Result<void> TerrainEditMode::MakeNewLayers(Span<const TerrainNewLayer> rows, bool importsFiles,
                                            Array<TerrainNewCreateLayer>& out) const noexcept {
    if (auto reserved = out.TryReserve(rows.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainNewLayer& row : rows) {
        // CheckRead가 파일이 있는 줄을 모두 읽은 것을 보았다.
        const TerrainWeightReading* reading =
            importsFiles && !row.file.IsEmpty() ? weights_.Loaded(row.name) : nullptr;
        // 자리를 확보했다.
        (void)out.TryPushBack({.name = row.name,
                               .layerInfo = row.layerInfo,
                               .weights = reading != nullptr ? &reading->image : nullptr});
    }

    return Result<void>::Success();
}

void TerrainEditMode::CreateNow(bool importsFiles) noexcept {
    TerrainNewCreatePlan plan;
    Array<TerrainNewCreateLayer> layers(allocator_);
    auto read = ReadCreatePlan(plan);
    if (read) {
        read = MakeNewLayers(plan.rows.View(), importsFiles, layers);
    }

    if (!read) {
        Log::Error(LogTerrainEditor, "The terrain tool settings could not be read: {Error}",
                   ErrorCodeName(read.Error()));
        NoteReading(TerrainAfterReading::Create, ui::NoticeKind::Error, TerrainNewFailedText());
        return;
    }

    if (NewSharesLayerInfo(layers.View())) {
        NoteReading(TerrainAfterReading::Create, ui::NoticeKind::Warning,
                    TerrainTargetLayerRefusalText(TerrainTargetLayerRefusal::LayerInfoInUse));
        return;
    }

    FinishPress();
    plan.params.level = services_->levels->Level();
    auto created = TerrainNewCreate::Run(*target_, service_, plan.params,
                                         {.heights = importsFiles ? reader_.Reading() : nullptr,
                                          .layers = layers.View(),
                                          .alphamapType = plan.alphamapType});
    if (!created) {
        Log::Error(LogTerrainEditor, "The terrain could not be created: {Error}",
                   ErrorCodeName(created.Error()));
        NoteReading(TerrainAfterReading::Create, ui::NoticeKind::Error, TerrainNewFailedText());
        return;
    }

    // 색인에 새로 생긴 지형이 대상이 된다(Manage 탭은 Select를 기억한다). 바로 높이를 고칠 수 있게
    // Sculpt 도구로 옮긴다(UE).
    SelectOnly(created.Value());
    RefreshTarget();
    (void)SetTool(TerrainToolKind::Sculpt);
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

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
