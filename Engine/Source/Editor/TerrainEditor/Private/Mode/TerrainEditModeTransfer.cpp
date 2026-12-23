// 지형 편집 모드의 Import/Export 도구(Docs/Design/Terrain 8.9.8절 TN7g3): 파일을 놓는 자리,
// 가져오기, 내보내기, 알림. 파일을 고르고 읽는 것은 New와 함께 TerrainEditModeNew.cpp가 한다.
#include "TerrainEditMode.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTransaction.h"
#include "TerrainEditText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Rect.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Platform/File.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainHeightImage.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainHeightExport.h>
#include <TerrainTools/World/TerrainHeightImport.h>
#include <World/World.h>

namespace rocks {

namespace {

// 레벨의 undo 메뉴에 보이는 이름이다(UE).
constexpr StringView TransferImportTitle("Importing Terrain Heightmap");
// 확장자를 적지 않은 파일의 형식이다(UE).
constexpr StringView TransferDefaultExtension("png");

// 화면에 보일 파일 이름이다. 이름이 없으면 경로 전체다.
StringView TransferFileName(StringView path) noexcept {
    const auto name = Path::FileName(path);
    return name && !name.Value().IsEmpty() ? name.Value() : path;
}

} // namespace

// 크기가 다른 파일을 넣을지 물은 것이다. 답은 이것이 살아 있을 때만 듣는다.
struct TerrainEditMode::ImportQuestion {
    TerrainFileSize file;
    TerrainFileSize terrain;
};

// --- 상태

void TerrainEditMode::SetExporting(bool exporting) noexcept {
    if (isExporting_ == exporting) {
        return;
    }

    isExporting_ = exporting;
    EndTransfer();
    modes_.RequestUpdate();
}

void TerrainEditMode::EndTransfer() noexcept {
    importGizmo_->End();
    importQuestion_ = {};
    transferNotice_ = {};
    if (afterReading_ == TerrainAfterReading::Import) {
        afterReading_ = TerrainAfterReading::None;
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
        return show(ui::NoticeKind::Info, TerrainExportingText(TransferFileName(writer_.Path())));
    }

    // 지금 할 수 없는 까닭이 앞에 한 일보다 먼저다. 읽지 못한 까닭은 파일 칸이 보인다.
    const TerrainHeightReading* reading = isExporting_ ? nullptr : reader_.Reading();
    const bool canRead = reading != nullptr && !reading->report.IsError();
    if (canRead && !importGizmo_->Touches(reading->image.size)) {
        return show(ui::NoticeKind::Warning, TerrainImportOutsideText());
    }

    if (isExporting_ && ReadExport().HasUnknownFormat()) {
        return show(ui::NoticeKind::Warning, TerrainExportFormatText());
    }

    if (transferNotice_) {
        return show(transferNotice_->kind, transferNotice_->message.Clone());
    }

    return canRead && reading->report.outcome == TerrainFileOutcome::Warning
               ? show(ui::NoticeKind::Warning, reading->report.message.Clone())
               : Shown();
}

// --- 가져오기

TerrainEditBlock TerrainEditMode::ImportBlock() const noexcept {
    const TerrainEditBlock block = Block();
    return block != TerrainEditBlock::None ? block : LayerBlock();
}

bool TerrainEditMode::CanImportHeights() const noexcept {
    if (!IsPlacingImport() || !modes_.CanEdit() || document_->History().IsOpen()) {
        return false;
    }

    const TerrainHeightReading* reading = reader_.Reading();
    return reading != nullptr && !reading->report.IsError() &&
           importGizmo_->Touches(reading->image.size);
}

Optional<TerrainEditMode::ImportQuestion>
TerrainEditMode::ImportSizeQuestion(const TerrainHeightReading& reading) const noexcept {
    const Optional<TerrainImportPlacement> placement = importGizmo_->Placement();
    TerrainWorldSubsystem* subsystem = placement ? target_->Subsystem() : nullptr;
    const Optional<TerrainBrushSpace> space =
        subsystem != nullptr ? TerrainBrushSpace::Of(*subsystem, target_->TerrainGuid())
                             : Optional<TerrainBrushSpace>();
    // 너무 넓은 지형은 ImportTerrainHeights가 거부한다.
    const Optional<TerrainFileSize> size =
        space ? space->VertexSize() : Optional<TerrainFileSize>();
    const bool isFitted = placement && (placement->transform == TerrainImportTransform::Expand ||
                                        placement->transform == TerrainImportTransform::Resample);
    return isFitted && size && !(*size == reading.image.size)
               ? Optional<ImportQuestion>(
                     ImportQuestion{.file = reading.image.size, .terrain = *size})
               : Optional<ImportQuestion>();
}

void TerrainEditMode::ImportHeights(const ui::Element& from) noexcept {
    FinishPress();
    // 남은 병합을 먼저 한다. 대상이 사라졌으면 도구가 바뀐다.
    RefreshStale();
    if (!CanImportHeights()) {
        return;
    }

    importQuestion_ = {};
    transferNotice_ = {};
    modes_.RequestUpdate();
    if (const TerrainEditBlock block = ImportBlock(); block != TerrainEditBlock::None) {
        prompter_->ShowBlocked(from, services_->shaper, block);
        return;
    }

    const Optional<ImportQuestion> question = ImportSizeQuestion(*reader_.Reading());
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
        CanImportHeights() ? ImportSizeQuestion(*reader_.Reading()) : Optional<ImportQuestion>();
    // 묻는 동안 파일이나 지형이 달라졌으면 그 답은 다른 것에 대한 답이다.
    if (now && now->file == asked->file && now->terrain == asked->terrain &&
        ImportBlock() == TerrainEditBlock::None) {
        ContinueImport();
    }
}

void TerrainEditMode::ContinueImport() noexcept {
    const TerrainHeightReading& reading = *reader_.Reading();
    if (!reading.file.HasChanged(platform::PhysicalFileSystem())) {
        ImportNow(reading);
        return;
    }

    if (!ReadAgain(TerrainAfterReading::Import)) {
        NoteTransfer(ui::NoticeKind::Error, TerrainImportFailedText());
    }
}

void TerrainEditMode::ImportNow(const TerrainHeightReading& reading) noexcept {
    const Optional<TerrainImportPlacement> placement = importGizmo_->Placement();
    if (!placement) {
        return;
    }

    IntRect changed;
    TerrainToolTransaction transaction(*target_, TransferImportTitle);
    const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        auto imported = ImportTerrainHeights(target_->GetWorld(), target_->TerrainGuid(),
                                             target_->EditLayer(), reading.image, *placement, sink);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        changed = imported.Value();
        return Result<void>::Success();
    };
    if (auto applied = transaction.Run(TerrainToolTransaction::Edit::CreateLambda(edit));
        !applied) {
        // 다른 편집에 막혀 열지 못한 것은 Transaction이 이미 알렸다.
        if (transaction.IsOpen() || applied.Error() != ErrorCode::Busy) {
            Log::Error(LogTerrainEditor, "\"{Title}\" failed and was undone: {Error}",
                       TransferImportTitle, ErrorCodeName(applied.Error()));
        }

        transaction.Cancel();
        NoteTransfer(ui::NoticeKind::Error, TerrainImportFailedText());
        return;
    }

    transaction.Close();
    NoteTransfer(ui::NoticeKind::Info,
                 changed.IsEmpty() ? TerrainImportUnchangedText()
                                   : TerrainImportedText(TransferFileName(reading.path.View())));
}

// --- 내보내기

TerrainEditMode::ExportState TerrainEditMode::ReadExport() const noexcept {
    ExportState state;
    auto borrow = document_->Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    if (!settings) {
        Log::Error(LogTerrainEditor, "The terrain tool settings could not be read: {Error}",
                   ErrorCodeName(settings.Error()));
        return state;
    }

    const StringView file = settings.Value()->heightmapExportFile.View();
    const TerrainHeightFormatRef format =
        file.IsEmpty() ? TerrainHeightFormatRef() : service_.FileFormats().FindHeight(file);
    state.hasFile = !file.IsEmpty();
    state.canWrite = format && format->CanWrite();
    state.usesLayer = settings.Value()->exportEditLayer;
    return state;
}

bool TerrainEditMode::CanExportHeights() const noexcept {
    if (kind_ != TerrainToolKind::ImportExport || !isExporting_ || !modes_.CanEdit() ||
        writer_.IsWriting() || document_->History().IsOpen()) {
        return false;
    }

    const TerrainInfo* info = target_->Info();
    if (info == nullptr || info->ComponentCount() == 0 || !target_->HasOwner()) {
        return false;
    }

    const ExportState state = ReadExport();
    return state.hasFile && state.canWrite &&
           (!state.usesLayer || !(target_->EditLayer() == Guid{}));
}

void TerrainEditMode::ExportHeights() noexcept {
    FinishPress();
    // 남은 병합을 먼저 한다. 대상이 사라졌으면 도구가 바뀐다.
    RefreshStale();
    if (!CanExportHeights()) {
        return;
    }

    transferNotice_ = {};
    modes_.RequestUpdate();
    if (auto started = StartExport(); !started) {
        Log::Error(LogTerrainEditor, "The terrain heights could not be exported: {Error}",
                   ErrorCodeName(started.Error()));
        NoteTransfer(ui::NoticeKind::Error, TerrainExportFailedText());
        return;
    }

    // 내보낸 파일을 다시 넣으면 제자리에 들어간다(UE).
    PlaceImport();
}

Result<void> TerrainEditMode::StartExport() noexcept {
    String path(allocator_);
    bool usesLayer = true;
    {
        auto borrow = document_->Read();
        if (!borrow) {
            return Result<void>::Failure(borrow.Error());
        }

        auto settings = borrow.Value().Get();
        if (!settings) {
            return Result<void>::Failure(settings.Error());
        }

        usesLayer = settings.Value()->exportEditLayer;
        if (auto copied = path.TryAssign(settings.Value()->heightmapExportFile.View()); !copied) {
            return copied;
        }
    }

    // 병합 높이는 마지막 병합의 결과다. 병합하지 못한 것이 남았으면 낡은 값을 쓰지 않는다.
    if (TerrainEditorMerge* merge = target_->Merge(); !usesLayer && merge != nullptr) {
        merge->Tick();
        if (target_->Subsystem()->HasMergeRequests(target_->TerrainGuid())) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }
    }

    TerrainHeightImage image;
    World& world = target_->GetWorld();
    auto read = usesLayer ? ReadTerrainLayerHeights(world, target_->TerrainGuid(),
                                                    target_->EditLayer(), image)
                          : ReadTerrainMergedHeights(world, target_->TerrainGuid(), image);
    return read ? writer_.Start(path.View(), service_.FileFormats().FindHeight(path.View()),
                                Move(image))
                : Move(read);
}

void TerrainEditMode::ChooseExportFile(StringView file) noexcept {
    String path(allocator_);
    auto made = path.TryAssign(file);
    if (made && !file.IsEmpty()) {
        const auto extension = Path::Extension(file);
        if (extension && extension.Value().IsEmpty()) {
            auto named = Path::SetExtension(allocator_, file, TransferDefaultExtension);
            made = named ? Result<void>::Success() : Result<void>::Failure(named.Error());
            if (named) {
                path = Move(named.Value());
            }
        }
    }

    if (!made) {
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
    const TerrainFileReport& report = writer_.Report();
    if (report.IsError()) {
        Log::Error(LogTerrainEditor, "The terrain heights could not be written to {File}: {Error}",
                   writer_.Path(), ErrorCodeName(report.error));
    }

    // 도구를 바꾼 뒤에 끝났으면 알리지 않는다.
    if (kind_ != TerrainToolKind::ImportExport || !isExporting_) {
        return;
    }

    if (report.outcome == TerrainFileOutcome::Success) {
        NoteTransfer(ui::NoticeKind::Info, TerrainExportedText(TransferFileName(writer_.Path())));
        return;
    }

    NoteTransfer(report.IsError() ? ui::NoticeKind::Error : ui::NoticeKind::Warning,
                 report.message.Clone());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
