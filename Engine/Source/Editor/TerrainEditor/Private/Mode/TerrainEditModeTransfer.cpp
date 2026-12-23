// 지형 편집 모드의 Import/Export 도구(Docs/Design/Terrain 8.9.8절 TN7g3, 8.10.6절 TN8e2): 체크와
// 칠 layer의 파일, 내보내기, 알림. 가져오기는 TerrainEditModeImport.cpp가 한다.
#include "TerrainEditMode.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainExportFiles.h"
#include "../Import/TerrainExportPath.h"
#include "../Import/TerrainExportTarget.h"
#include "../Import/TerrainFileTransfer.h"
#include "../Layers/TerrainNewLayer.h"
#include "../Layers/TerrainNewLayerEditing.h"
#include "../TerrainEditorLog.h"
#include "TerrainEditText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainLayerFileValues.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView TerrainSelectLayerFileTitle("Select Layer File");
constexpr StringView TerrainChooseLayerFileTitle("Choose Layer File");
constexpr StringView TerrainResetLayerFileTitle("Reset Layer File");

} // namespace

// --- 체크한 파일

Result<void> TerrainEditMode::CollectFileLayers(Array<TerrainFileLayer>& layers) const noexcept {
    return CollectTerrainFileLayers(*target_, layers);
}

TerrainTransferSelection TerrainEditMode::ReadFiles() const noexcept {
    if (kind_ != TerrainToolKind::New) {
        return ReadTransfer();
    }

    TerrainTransferSelection selection;
    Array<TerrainNewLayer> rows(allocator_);
    auto read = newLayers_->Collect(rows);
    if (read) {
        auto borrow = document_->Read();
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        read = settings ? selection.ReadNew(*settings.Value(), rows.View())
                        : Result<void>::Failure(settings.Error());
    }

    if (!read) {
        Log::Error(LogTerrainEditor, "The files of the new terrain could not be read: {Error}",
                   ErrorCodeName(read.Error()));
    }

    return selection;
}

TerrainTransferSelection TerrainEditMode::ReadTransfer() const noexcept {
    TerrainTransferSelection selection;
    Array<TerrainFileLayer> layers(allocator_);
    auto read = CollectFileLayers(layers);
    if (read) {
        auto borrow = document_->Read();
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        read = settings ? selection.Read(*settings.Value(), layers.View(), isExporting_)
                        : Result<void>::Failure(settings.Error());
    }

    if (!read) {
        Log::Error(LogTerrainEditor, "The files to import or export could not be read: {Error}",
                   ErrorCodeName(read.Error()));
    }

    return selection;
}

void TerrainEditMode::SetUsesHeightmapFile(bool uses) noexcept {
    transferNotice_ = {};
    // 실패는 문서가 로그로 남긴다.
    (void)document_->SetUsesHeightmapFile(uses);
    modes_.RequestUpdate();
}

void TerrainEditMode::SetLayerFileSelected(StringView layer, bool selected) noexcept {
    ChangeLayerFile(
        layer, TerrainSelectLayerFileTitle,
        [selected](TerrainLayerFileValues& values) noexcept { values.isSelected = selected; });
}

bool TerrainEditMode::HasLayerFile(StringView layer) const noexcept {
    auto borrow = document_->Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    return settings && settings.Value()->FindLayerFile(layer) != nullptr;
}

void TerrainEditMode::ResetLayerFile(StringView layer) noexcept {
    ChangeLayerFile(layer, TerrainResetLayerFileTitle,
                    [](TerrainLayerFileValues& values) noexcept { values = {}; });
}

void TerrainEditMode::ChooseLayerFile(StringView layer, StringView file) noexcept {
    // file은 도구 설정의 것일 수 있다.
    String path(allocator_);
    const bool isExporting = isExporting_ && kind_ != TerrainToolKind::New;
    const auto made = isExporting ? MakeTerrainExportPath(file, path) : path.TryAssign(file);
    if (!made) {
        Log::Error(LogTerrainEditor,
                   "The file {File} of the layer {Layer} could not be chosen: "
                   "{Error}",
                   file, layer, ErrorCodeName(made.Error()));
        return;
    }

    KeepImportFolder(path.View());
    if (!isExporting) {
        // 같은 파일을 다시 고르면 다시 연다.
        ForgetLayerReading(layer);
    }

    if (kind_ == TerrainToolKind::New) {
        newNotice_ = {};
        (void)newLayers_->SetFile(layer, path.View());
        return;
    }

    ChangeLayerFile(layer, TerrainChooseLayerFileTitle,
                    [this, &path](TerrainLayerFileValues& values) noexcept {
                        (isExporting_ ? values.exportFile : values.importFile) = path.View();
                    });
}

void TerrainEditMode::ForgetLayerReading(StringView layer) noexcept {
    NamePool* names = target_->GetWorld().Objects().Names();
    if (const auto name =
            names != nullptr ? names->TryFind(layer) : Result<Name>::Failure(ErrorCode::NotFound)) {
        weights_.Forget(name.Value());
    }
}

template <class Change>
void TerrainEditMode::ChangeLayerFile(StringView layer, StringView title,
                                      Change&& change) noexcept {
    transferNotice_ = {};
    // 글은 도구 설정의 것이고, SetLayerFile이 바꾸기 전에 복사한다.
    TerrainLayerFileValues values;
    {
        auto borrow = document_->Read();
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        if (!settings) {
            Log::Error(LogTerrainEditor, "The terrain tool settings could not be read: {Error}",
                       ErrorCodeName(settings.Error()));
            return;
        }

        values = TerrainLayerFileValues::Of(settings.Value()->FindLayerFile(layer));
    }

    change(values);
    // 실패는 문서가 로그로 남긴다.
    (void)document_->SetLayerFile(layer, values, title);
    RefreshLayerFiles();
    modes_.RequestUpdate();
}

// --- 상태

void TerrainEditMode::SetExporting(bool exporting) noexcept {
    if (isExporting_ == exporting) {
        return;
    }

    isExporting_ = exporting;
    EndTransfer();
    RefreshLayerFiles();
    modes_.RequestUpdate();
}

void TerrainEditMode::EndTransfer() noexcept {
    importGizmo_->End();
    importQuestion_ = {};
    transferNotice_ = {};
    if (afterReading_ == TerrainAfterReading::Import) {
        ForgetAfterReading();
    }
}

void TerrainEditMode::PlaceImport() noexcept {
    if (auto placed = document_->PlaceImportPosition(IntVec2()); !placed) {
        Log::Warning(LogTerrainEditor,
                     "The import position could not return to the corner of the terrain: {Error}",
                     ErrorCodeName(placed.Error()));
    }
}

void TerrainEditMode::NoteTransfer(ui::NoticeKind kind, Text&& message) noexcept {
    transferNotice_ = TerrainEditNotice{.kind = kind, .message = Move(message)};
    modes_.RequestUpdate();
}

Optional<TerrainEditNotice> TerrainEditMode::TransferNotice() const noexcept {
    using Shown = Optional<TerrainEditNotice>;
    const auto show = [](ui::NoticeKind kind, Text&& message) noexcept {
        return Shown(TerrainEditNotice{.kind = kind, .message = Move(message)});
    };
    if (writer_.IsWriting()) {
        return show(ui::NoticeKind::Info,
                    TerrainExportingText(TerrainFileDisplayName(writer_.Path()), writer_.Count()));
    }

    if (afterReading_ == TerrainAfterReading::Import) {
        return show(ui::NoticeKind::Info, TerrainReadingText());
    }

    // 지금 할 수 없는 까닭이 앞에 한 일보다 먼저다. 읽지 못한 까닭은 파일 칸이 보인다.
    const TerrainTransferSelection selection = ReadTransfer();
    if (isExporting_) {
        const ExportState state = ReadExport(selection);
        if (state.hasUnknownFormat || state.hasClash) {
            return show(ui::NoticeKind::Warning, state.hasUnknownFormat ? TerrainExportFormatText()
                                                                        : TerrainExportClashText());
        }
    } else if (const Optional<TerrainFileSize> size = ImportSize(selection);
               size && !importGizmo_->Touches(*size)) {
        return show(ui::NoticeKind::Warning, TerrainImportOutsideText());
    }

    if (transferNotice_) {
        return show(transferNotice_->kind, transferNotice_->message.Clone());
    }

    if (const TerrainFileReport* warning = isExporting_ ? nullptr : ImportWarning(selection)) {
        return show(ui::NoticeKind::Warning, warning->message.Clone());
    }

    // 하나라도 골랐으면 나머지가 빠진 까닭으로 단추가 꺼져 있다.
    return selection.FileCount() > 0 && !selection.HasEveryFile()
               ? show(ui::NoticeKind::Info, TerrainTransferMissingFileText())
               : Shown();
}

const TerrainFileReport*
TerrainEditMode::ImportWarning(const TerrainTransferSelection& selection) const noexcept {
    const TerrainHeightReading* heights = selection.usesHeightmap ? reader_.Reading() : nullptr;
    if (heights != nullptr && heights->report.outcome == TerrainFileOutcome::Warning) {
        return &heights->report;
    }

    for (const TerrainTransferSelection::Layer& layer : selection.layers) {
        const TerrainWeightReading* reading = weights_.Find(layer.name);
        if (reading != nullptr && reading->report.outcome == TerrainFileOutcome::Warning) {
            return &reading->report;
        }
    }

    return nullptr;
}

// --- 내보내기

TerrainEditMode::ExportState
TerrainEditMode::ReadExport(const TerrainTransferSelection& selection) const noexcept {
    ExportState state;
    // 형식은 견주는 동안 산다.
    TerrainHeightFormatRef heightFormat;
    Array<TerrainWeightFormatRef> weightFormats(allocator_);
    Array<TerrainExportTarget> targets(allocator_);
    auto listed = targets.TryReserve(selection.Count());
    if (listed) {
        listed = weightFormats.TryReserve(selection.layers.Size());
    }

    if (!listed) {
        Log::Error(LogTerrainEditor, "The export files could not be checked: {Error}",
                   ErrorCodeName(listed.Error()));
        return state;
    }

    const auto add = [&](StringView path, const TerrainFileFormat* format) noexcept {
        if (path.IsEmpty()) {
            return;
        }

        if (format != nullptr && format->CanWrite()) {
            (void)targets.TryPushBack({.path = path, .format = format}); // 자리를 확보했다
        } else {
            state.hasUnknownFormat = true;
        }
    };
    if (selection.usesHeightmap) {
        heightFormat = service_.FileFormats().FindHeight(selection.heightmapFile.View());
        add(selection.heightmapFile.View(), heightFormat.format.Get());
    }

    for (const TerrainTransferSelection::Layer& layer : selection.layers) {
        TerrainWeightFormatRef format = service_.FileFormats().FindWeight(layer.file.View());
        add(layer.file.View(), format.format.Get());
        (void)weightFormats.TryPushBack(Move(format));
    }

    const auto clash = HasTerrainExportClash(targets.View());
    if (!clash) {
        Log::Error(LogTerrainEditor, "The export files could not be compared: {Error}",
                   ErrorCodeName(clash.Error()));
        return state;
    }

    state.hasClash = clash.Value();
    state.isReady = selection.HasEveryFile() && !state.hasUnknownFormat && !state.hasClash;
    return state;
}

bool TerrainEditMode::CanExportFiles() const noexcept {
    if (kind_ != TerrainToolKind::ImportExport || !isExporting_ || !modes_.CanEdit() ||
        writer_.IsWriting() || document_->History().IsOpen()) {
        return false;
    }

    const TerrainInfo* info = target_->Info();
    if (info == nullptr || info->ComponentCount() == 0 || !target_->HasOwner()) {
        return false;
    }

    const TerrainTransferSelection selection = ReadTransfer();
    return ReadExport(selection).isReady &&
           (!selection.usesEditLayer || !(target_->EditLayer() == Guid{}));
}

void TerrainEditMode::ExportFiles() noexcept {
    FinishPress();
    // 남은 병합을 먼저 한다. 대상이 사라졌으면 도구가 바뀐다.
    RefreshStale();
    if (!CanExportFiles()) {
        return;
    }

    transferNotice_ = {};
    modes_.RequestUpdate();
    if (auto started = StartExport(ReadTransfer()); !started) {
        Log::Error(LogTerrainEditor, "The terrain could not be exported: {Error}",
                   ErrorCodeName(started.Error()));
        NoteTransfer(ui::NoticeKind::Error, TerrainExportFailedText());
        return;
    }

    // 내보낸 파일을 다시 넣으면 제자리에 들어간다(UE).
    PlaceImport();
}

Result<void> TerrainEditMode::StartExport(const TerrainTransferSelection& selection) noexcept {
    // 쓰는 동안 지형을 고쳐도 모두 지금의 값이다.
    TerrainExportFiles files;
    if (selection.usesHeightmap) {
        TerrainSampleExport<uint16> file;
        file.format = service_.FileFormats().FindHeight(selection.heightmapFile.View());
        auto read = file.path.TryAssign(selection.heightmapFile.View());
        if (read) {
            read = ReadTerrainExportHeights(*target_, selection.usesEditLayer, file.image);
        }

        if (read) {
            read = files.heights.TryPushBack(Move(file));
        }

        if (!read) {
            return read;
        }
    }

    for (const TerrainTransferSelection::Layer& layer : selection.layers) {
        TerrainSampleExport<uint8> file;
        file.format = service_.FileFormats().FindWeight(layer.file.View());
        auto read = file.path.TryAssign(layer.file.View());
        if (read) {
            read = ReadTerrainExportWeights(*target_, selection.usesEditLayer, layer.layerInfo,
                                            file.image);
        }

        if (read) {
            read = files.weights.TryPushBack(Move(file));
        }

        if (!read) {
            return read;
        }
    }

    return writer_.Start(Move(files));
}

void TerrainEditMode::ChooseExportFile(StringView file) noexcept {
    String path(allocator_);
    if (auto made = MakeTerrainExportPath(file, path); !made) {
        Log::Error(LogTerrainEditor, "The export file {File} could not be chosen: {Error}", file,
                   ErrorCodeName(made.Error()));
        return;
    }

    KeepImportFolder(path.View());
    transferNotice_ = {};
    // 실패는 문서가 로그로 남긴다.
    (void)document_->SetExportFile(path.View());
    modes_.RequestUpdate();
}

void TerrainEditMode::NoteExported() noexcept {
    // 쓰지 못한 까닭은 writer_가 로그에 남겼다. 도구를 바꾼 뒤에 끝났으면 알리지 않는다.
    if (kind_ != TerrainToolKind::ImportExport || !isExporting_) {
        return;
    }

    const TerrainFileReport& report = writer_.Report();
    if (report.outcome == TerrainFileOutcome::Success) {
        NoteTransfer(ui::NoticeKind::Info,
                     TerrainExportedText(TerrainFileDisplayName(writer_.Path()), writer_.Count()));
        return;
    }

    NoteTransfer(report.IsError() ? ui::NoticeKind::Error : ui::NoticeKind::Warning,
                 report.message.Clone());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
