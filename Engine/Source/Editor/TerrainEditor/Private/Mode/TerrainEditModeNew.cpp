// 지형 편집 모드의 가져오기와 새 지형 만들기(Docs/Design/Terrain 7.9.5절과 7.9.6절).
#include "TerrainEditMode.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainNewCreate.h"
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

namespace rocks {

namespace {

constexpr StringView TerrainFitTitle("Fit New Terrain To Data");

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
    newNotice_ = TerrainNewNotice::None;
    transferNotice_ = {};
    afterReading_ = TerrainAfterReading::None;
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

    newNotice_ = TerrainNewNotice::None;
    transferNotice_ = {};
    afterReading_ = TerrainAfterReading::None;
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

    if (afterReading_ != TerrainAfterReading::None) {
        const TerrainAfterReading next = afterReading_;
        afterReading_ = TerrainAfterReading::None;
        FinishRereading(next);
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
    afterReading_ = TerrainAfterReading::None;
    StartReading(path.View(), flipY);
}

// --- 새 지형 만들기

void TerrainEditMode::SetImporting(bool importing) noexcept {
    if (isImporting_ == importing) {
        return;
    }

    isImporting_ = importing;
    afterReading_ = TerrainAfterReading::None;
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

    if (!ReadAgain(TerrainAfterReading::Create)) {
        newNotice_ = TerrainNewNotice::CreateFailed;
    }

    modes_.RequestUpdate();
}

bool TerrainEditMode::ReadAgain(TerrainAfterReading next) noexcept {
    // 읽기를 시작하면 reading이 사라진다.
    const TerrainHeightReading& reading = *reader_.Reading();
    const bool flipY = reading.flipY;
    String path(allocator_);
    if (auto copied = path.TryAssign(reading.path.View()); !copied) {
        Log::Error(LogTerrainEditor, "The changed heightmap file could not be read again: {Error}",
                   ErrorCodeName(copied.Error()));
        return false;
    }

    rereadSize_ = reading.image.size;
    StartReading(path.View(), flipY, rereadSize_);
    afterReading_ = reader_.IsReading() ? next : TerrainAfterReading::None;
    return reader_.IsReading();
}

void TerrainEditMode::FinishRereading(TerrainAfterReading next) noexcept {
    modes_.RequestUpdate();
    const TerrainHeightReading* reading = reader_.Reading();
    if (reading == nullptr || reading->report.IsError()) {
        // 파일 줄이 까닭을 보인다.
        return;
    }

    const bool isSameSize = reading->image.size == rereadSize_;
    if (next == TerrainAfterReading::Import) {
        // 읽는 동안 편집할 수 없게 되었으면 넣지 않는다.
        if (isSameSize && CanImportHeights()) {
            ImportNow(*reading);
        } else if (!isSameSize) {
            NoteTransfer(ui::NoticeKind::Warning, TerrainImportSizeChangedText());
        } else {
            Log::Warning(LogTerrainEditor, "The heightmap file was read again but not imported "
                                           "because the terrain can no longer be edited");
            NoteTransfer(ui::NoticeKind::Error, TerrainImportFailedText());
        }

        return;
    }

    if (isSameSize) {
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
