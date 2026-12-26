// 지형 편집 모드의 Import/Export 도구의 가져오기(Docs/Design/Terrain 8.9.8절 TN7g3, 8.10.6절
// TN8e2): 고른 파일의 크기, 물음, 다시 읽기, 넣기. 높이 파일을 고르고 읽는 것은 New와 함께
// TerrainEditModeNew.cpp가 한다.
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainFileTransfer.h"
#include "../Import/TerrainWeightImport.h"
#include "../TerrainEditorLog.h"
#include "TerrainEditText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Rect.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Platform/File.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainFileTiles.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainImportPlacement.h>

namespace rocks {

namespace {

bool ImportHasSize(const TerrainWeightReading& reading, const TerrainFileSize& size) noexcept {
    for (const TerrainFileSize& candidate : reading.file.Sizes()) {
        if (candidate == size) {
            return true;
        }
    }

    return false;
}

bool ImportIsSamePlacement(const Optional<TerrainImportPlacement>& left,
                           const Optional<TerrainImportPlacement>& right) noexcept {
    if (!left || !right) {
        return !left && !right;
    }

    return left->transform == right->transform && left->position == right->position;
}

} // namespace

// 크기가 다른 파일을 넣을지 물은 것이다. 답은 이것이 살아 있을 때만 듣는다.
struct TerrainEditMode::ImportQuestion {
    TerrainFileSize file;
    TerrainFileSize terrain;
};

// --- 칠 layer의 파일

bool TerrainEditMode::HasChangedPackages() const noexcept {
    return document_ && layerFilesRevision_ != service_.PackagesRevision() &&
           !document_->History().IsOpen();
}

bool TerrainEditMode::HasChangedPreviews() const noexcept {
    return preferences_ && shownPreviews_ != ShowsLayerPreviews();
}

void TerrainEditMode::RefreshLayerFiles() noexcept {
    layerFilesRevision_ = service_.PackagesRevision();
    if (!ReadsImport()) {
        weights_.Clear();
        return;
    }

    const TerrainTransferSelection selection = ReadFiles();
    Array<TerrainWeightReader::Request> requests(allocator_);
    if (auto listed = ListWeightRequests(selection, requests); !listed) {
        Log::Error(LogTerrainEditor, "The layer files could not be opened: {Error}",
                   ErrorCodeName(listed.Error()));
        return;
    }

    weights_.Sync(requests.View(), selection.flipY, service_.FileFormats());
}

Result<void>
TerrainEditMode::ListWeightRequests(const TerrainTransferSelection& selection,
                                    Array<TerrainWeightReader::Request>& requests) const noexcept {
    for (const TerrainTransferSelection::Layer& layer : selection.layers) {
        if (layer.file.IsEmpty()) {
            continue;
        }

        if (auto added = requests.TryPushBack({.layer = layer.name, .path = layer.file.View()});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Optional<TerrainFileSize> TerrainEditMode::TerrainVertexSize() const noexcept {
    TerrainWorldSubsystem* subsystem = target_->Subsystem();
    const Optional<TerrainBrushSpace> space =
        subsystem != nullptr ? TerrainBrushSpace::Of(*subsystem, target_->TerrainGuid())
                             : Optional<TerrainBrushSpace>();
    // 너무 넓은 지형은 ImportTerrainHeights가 거부한다.
    return space ? space->VertexSize() : Optional<TerrainFileSize>();
}

Optional<TerrainFileSize>
TerrainEditMode::ImportSize(const TerrainTransferSelection& selection) const noexcept {
    if (selection.usesHeightmap) {
        const TerrainHeightReading* reading = reader_.Reading();
        return reading != nullptr && !reading->report.IsError()
                   ? Optional<TerrainFileSize>(reading->image.size)
                   : Optional<TerrainFileSize>();
    }

    for (const TerrainTransferSelection::Layer& layer : selection.layers) {
        const TerrainWeightReading* reading = weights_.Find(layer.name);
        if (reading == nullptr || reading->report.IsError()) {
            continue;
        }

        const Optional<TerrainFileSize> terrain = TerrainVertexSize();
        return terrain && ImportHasSize(*reading, *terrain) ? *terrain : reading->file.Sizes()[0];
    }

    return {};
}

Optional<TerrainFileSize> TerrainEditMode::ImportSize() const noexcept {
    return ReadsImport() ? ImportSize(ReadFiles()) : Optional<TerrainFileSize>();
}

bool TerrainEditMode::AreLayersReady(const TerrainTransferSelection& selection,
                                     const TerrainFileSize& size) const noexcept {
    for (const TerrainTransferSelection::Layer& layer : selection.layers) {
        const TerrainWeightReading* reading = weights_.Find(layer.name);
        if (layer.layerInfo.IsNull() || reading == nullptr || reading->report.IsError() ||
            !ImportHasSize(*reading, size)) {
            return false;
        }
    }

    return true;
}

bool TerrainEditMode::HasTiledImport() const noexcept {
    if (!ReadsImport()) {
        return false;
    }

    const TerrainTransferSelection selection = ReadFiles();
    // 쓰지 않는 높이 파일은 비어 있다.
    if (TerrainFileTiles::IsPattern(selection.heightmapFile.View())) {
        return true;
    }

    for (const TerrainTransferSelection::Layer& layer : selection.layers) {
        if (TerrainFileTiles::IsPattern(layer.file.View())) {
            return true;
        }
    }

    return false;
}

Text TerrainEditMode::LayerFileError(Name layer) const noexcept {
    if (!ReadsImport()) {
        return {};
    }

    // Import의 줄은 layer info가 없으면 고를 수 없으므로 New에서만 없을 수 있다.
    const TerrainTransferSelection selection = ReadFiles();
    for (const TerrainTransferSelection::Layer& chosen : selection.layers) {
        if (chosen.name == layer && chosen.layerInfo.IsNull()) {
            return TerrainNewLayerFileNoInfoText();
        }
    }

    const TerrainWeightReading* reading = weights_.Find(layer);
    if (reading == nullptr) {
        return {};
    }

    if (reading->report.IsError()) {
        return reading->report.message.Clone();
    }

    const Optional<TerrainFileSize> size = ImportSize(selection);
    return size && !ImportHasSize(*reading, *size)
               ? TerrainImportMismatchText(reading->file.Sizes()[0], *size)
               : Text();
}

// --- 가져오기

TerrainEditBlock TerrainEditMode::ImportBlock() const noexcept {
    const TerrainEditBlock block = Block();
    return block != TerrainEditBlock::None ? block : LayerBlock();
}

bool TerrainEditMode::CanImportFiles() const noexcept {
    if (!IsPlacingImport() || afterReading_ == TerrainAfterReading::Import || !modes_.CanEdit() ||
        document_->History().IsOpen()) {
        return false;
    }

    const TerrainTransferSelection selection = ReadTransfer();
    const Optional<TerrainFileSize> size =
        selection.HasEveryFile() ? ImportSize(selection) : Optional<TerrainFileSize>();
    return size && AreLayersReady(selection, *size) && importGizmo_->Touches(*size);
}

Optional<TerrainEditMode::ImportQuestion>
TerrainEditMode::ImportSizeQuestion(const TerrainFileSize& file) const noexcept {
    const Optional<TerrainImportPlacement> placement = importGizmo_->Placement();
    const Optional<TerrainFileSize> size =
        placement ? TerrainVertexSize() : Optional<TerrainFileSize>();
    const bool isFitted = placement && (placement->transform == TerrainImportTransform::Expand ||
                                        placement->transform == TerrainImportTransform::Resample);
    return isFitted && size && !(*size == file)
               ? Optional<ImportQuestion>(ImportQuestion{.file = file, .terrain = *size})
               : Optional<ImportQuestion>();
}

void TerrainEditMode::ImportFiles(const ui::Element& from) noexcept {
    FinishPress();
    // 남은 병합을 먼저 한다. 대상이 사라졌으면 도구가 바뀐다.
    RefreshStale();
    if (!CanImportFiles()) {
        return;
    }

    importQuestion_ = {};
    transferNotice_ = {};
    modes_.RequestUpdate();
    if (const TerrainEditBlock block = ImportBlock(); block != TerrainEditBlock::None) {
        prompter_->ShowBlocked(from, services_->shaper, block);
        return;
    }

    if (ReadTransfer().HasSharedLayerInfo()) {
        NoteTransfer(ui::NoticeKind::Warning,
                     TerrainTargetLayerRefusalText(TerrainTargetLayerRefusal::LayerInfoInUse));
        return;
    }

    const Optional<ImportQuestion> question = ImportSizeQuestion(*ImportSize());
    if (!question) {
        ContinueImport();
        return;
    }

    auto kept = SharedPtr<ImportQuestion>::TryMake(allocator_, *question);
    if (!kept) {
        Log::Error(LogTerrainEditor, "The import could not ask about the size: {Error}",
                   ErrorCodeName(kept.Error()));
        NoteTransfer(ui::NoticeKind::Error, TerrainImportFailedText());
        return;
    }

    importQuestion_ = Move(kept.Value());
    const WeakPtr<ImportQuestion> weak = importQuestion_;
    prompter_->AskImportSize(from, services_->shaper, question->file, question->terrain,
                             Delegate<void()>::CreateLambda([this, weak]() noexcept {
                                 // 도구나 대상을 바꾸거나 모드를 끝내면 물음이 사라진다.
                                 if (weak.Lock()) {
                                     AcceptImportSize();
                                 }
                             }));
}

void TerrainEditMode::AcceptImportSize() noexcept {
    const SharedPtr<ImportQuestion> asked = Move(importQuestion_);
    importQuestion_ = {};
    const Optional<ImportQuestion> now =
        CanImportFiles() ? ImportSizeQuestion(*ImportSize()) : Optional<ImportQuestion>();
    // 묻는 동안 파일이나 지형이 달라졌으면 그 답은 다른 것에 대한 답이다.
    if (now && now->file == asked->file && now->terrain == asked->terrain &&
        ImportBlock() == TerrainEditBlock::None) {
        ContinueImport();
    }
}

void TerrainEditMode::ContinueImport() noexcept {
    if (auto started = StartPending(ReadTransfer(), TerrainAfterReading::Import); !started) {
        Log::Error(LogTerrainEditor, "The terrain files could not be read: {Error}",
                   ErrorCodeName(started.Error()));
        ForgetAfterReading();
        NoteTransfer(ui::NoticeKind::Error, TerrainImportFailedText());
    }
}

// --- 읽고 나서 할 일. 새 지형 만들기와 함께 쓴다.

Result<void> TerrainEditMode::StartPending(TerrainTransferSelection&& wanted,
                                           TerrainAfterReading next) noexcept {
    pending_ = Move(wanted);
    // 부르는 쪽이 크기가 있음을 보았다.
    rereadSize_ = *ImportSize(pending_);
    pendingPlacement_ = next == TerrainAfterReading::Import ? importGizmo_->Placement()
                                                            : Optional<TerrainImportPlacement>();
    pendingPlan_ = {};
    Array<TerrainWeightReader::Request> requests(allocator_);
    auto started = ListWeightRequests(pending_, requests);
    if (started && next == TerrainAfterReading::Create) {
        started = ReadCreatePlan(pendingPlan_);
    }

    if (started) {
        started =
            weights_.Load(requests.View(), pending_.flipY, service_.FileFormats(), rereadSize_);
    }

    if (!started) {
        return started;
    }

    afterReading_ = next;
    if (pending_.usesHeightmap &&
        reader_.Reading()->file.HasChanged(platform::PhysicalFileSystem()) && !ReadAgain()) {
        // 까닭은 ReadAgain이 로그에 남겼다.
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    // 높이만 쓰고 파일이 그대로면 읽을 것이 없다.
    if (!IsReadingPending()) {
        FinishReading();
    }

    return Result<void>::Success();
}

bool TerrainEditMode::ReadAgain() noexcept {
    // 읽기를 시작하면 reading이 사라진다.
    const TerrainHeightReading& reading = *reader_.Reading();
    const bool flipY = reading.flipY;
    String path(allocator_);
    if (auto copied = path.TryAssign(reading.path.View()); !copied) {
        Log::Error(LogTerrainEditor, "The changed heightmap file could not be read again: {Error}",
                   ErrorCodeName(copied.Error()));
        return false;
    }

    StartReading(path.View(), flipY, rereadSize_);
    return reader_.IsReading();
}

void TerrainEditMode::FinishReading() noexcept {
    modes_.RequestUpdate();
    const TerrainAfterReading next = afterReading_;
    const TerrainTransferSelection wanted = Move(pending_);
    const TerrainNewCreatePlan plan = Move(pendingPlan_);
    afterReading_ = TerrainAfterReading::None;
    if (CheckRead(wanted, plan, next)) {
        if (next == TerrainAfterReading::Create) {
            CreateNow(true);
        } else {
            ImportNow(wanted);
        }
    }

    // 넣었거나 멈췄다. 큰 값을 들고 있지 않는다.
    ForgetAfterReading();
}

bool TerrainEditMode::CheckRead(const TerrainTransferSelection& wanted,
                                const TerrainNewCreatePlan& plan,
                                TerrainAfterReading next) noexcept {
    const bool isCreating = next == TerrainAfterReading::Create;
    const Optional<TerrainImportPlacement> placement =
        isCreating ? Optional<TerrainImportPlacement>() : importGizmo_->Placement();
    bool isSame = ReadFiles() == wanted && ImportIsSamePlacement(placement, pendingPlacement_);
    if (isSame && isCreating) {
        TerrainNewCreatePlan now;
        const auto read = ReadCreatePlan(now);
        if (!read) {
            Log::Error(LogTerrainEditor, "The terrain tool settings could not be read: {Error}",
                       ErrorCodeName(read.Error()));
            NoteReading(next, ui::NoticeKind::Error, TerrainNewFailedText());
            return false;
        }

        isSame = now == plan;
    }

    if (!isSame) {
        NoteReading(next, ui::NoticeKind::Warning, TerrainImportChangedText());
        return false;
    }

    const TerrainHeightReading* heights = reader_.Reading();
    if (wanted.usesHeightmap && (heights == nullptr || heights->report.IsError())) {
        // 파일 줄이 까닭을 보인다.
        return false;
    }

    const Text failed = isCreating ? TerrainNewFailedText() : TerrainImportFailedText();
    bool isSameSize = !wanted.usesHeightmap || heights->image.size == rereadSize_;
    if (isCreating && !isSameSize) {
        // 새 크기에 맞춘 배치를 보이고 다시 누르게 한다.
        const Optional<TerrainSizing> sizing = ChooseImportSizing(*heights);
        // 실패는 문서가 로그로 남긴다.
        (void)document_->SetImport(heights->path.View(), heights->flipY,
                                   sizing ? &*sizing : nullptr);
        NoteReading(next, ui::NoticeKind::Warning, TerrainNewSizeChangedText());
        return false;
    }

    for (const TerrainTransferSelection::Layer& layer : wanted.layers) {
        const TerrainWeightReading* reading = weights_.Loaded(layer.name);
        const bool isRead = reading != nullptr && !reading->report.IsError();
        if (isRead && reading->image.size == rereadSize_) {
            continue;
        }

        // 고른 뒤에 파일이 달라졌다. 줄이 새 크기나 까닭을 보이게 다시 연다.
        Text reason = isRead || reading == nullptr ? Text() : reading->report.message.Clone();
        weights_.Forget(layer.name);
        RefreshLayerFiles();
        if (!isRead) {
            NoteReading(next, ui::NoticeKind::Error,
                        reason.IsEmpty() ? failed.Clone() : Move(reason));
            return false;
        }

        isSameSize = false;
    }

    if (!isSameSize) {
        NoteReading(next, ui::NoticeKind::Warning, TerrainImportSizeChangedText());
        return false;
    }

    // 읽는 동안 편집할 수 없게 되었으면 넣지 않는다. 줄이 연 파일은 다시 여는 중일 수 있어 보지
    // 않는다.
    const bool canEdit =
        modes_.CanEdit() && (isCreating || (ImportBlock() == TerrainEditBlock::None &&
                                            importGizmo_->Touches(rereadSize_)));
    if (!canEdit) {
        Log::Warning(LogTerrainEditor, "The terrain files were read but not used because the "
                                       "terrain can no longer be edited");
        NoteReading(next, ui::NoticeKind::Error, failed.Clone());
        return false;
    }

    return true;
}

void TerrainEditMode::ImportNow(const TerrainTransferSelection& selection) noexcept {
    const Optional<TerrainImportPlacement> placement = importGizmo_->Placement();
    if (!placement) {
        return;
    }

    Array<TerrainWeightImport> weights(allocator_);
    if (auto reserved = weights.TryReserve(selection.layers.Size()); !reserved) {
        Log::Error(LogTerrainEditor, "The terrain files could not be imported: {Error}",
                   ErrorCodeName(reserved.Error()));
        NoteTransfer(ui::NoticeKind::Error, TerrainImportFailedText());
        return;
    }

    for (const TerrainTransferSelection::Layer& layer : selection.layers) {
        // 자리를 확보했고, CheckRead가 모두 읽은 것을 보았다.
        (void)weights.TryPushBack(
            {.layerInfo = layer.layerInfo, .image = &weights_.Loaded(layer.name)->image});
    }

    const TerrainHeightImage* heights =
        selection.usesHeightmap ? &reader_.Reading()->image : nullptr;
    const Result<IntRect> changed =
        ApplyTerrainImport(*target_, heights, weights.View(), *placement);
    if (!changed) {
        NoteTransfer(ui::NoticeKind::Error, TerrainImportFailedText());
        return;
    }

    const TerrainWorldSubsystem* subsystem = target_->Subsystem();
    if (subsystem != nullptr && subsystem->HasMergeRequests(target_->TerrainGuid())) {
        // 까닭은 병합이 로그에 남겼다.
        NoteTransfer(ui::NoticeKind::Warning, TerrainImportNotMergedText());
        return;
    }

    NoteTransfer(ui::NoticeKind::Info,
                 changed.Value().IsEmpty()
                     ? TerrainImportUnchangedText(selection.Count())
                     : TerrainImportedText(TerrainFileDisplayName(selection.FirstFile()),
                                           selection.Count()));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
