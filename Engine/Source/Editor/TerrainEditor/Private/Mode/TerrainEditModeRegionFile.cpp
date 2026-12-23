// 지형 편집 모드의 Copy/Paste 상자의 높이 파일(Docs/Design/Terrain 8.9.8절 "상자의 파일").
#include "TerrainEditMode.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainExportPath.h"
#include "../TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Region/TerrainRegionClip.h>

namespace rocks {

namespace {

// document의 상자 파일을 out에 담는다. 읽지 못하면 Error 로그를 남기고 거짓이다.
bool ReadRegionFilePath(const TerrainToolDocument& document, String& out) noexcept {
    auto borrow = document.Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    const auto read = settings ? out.TryAssign(settings.Value()->regionHeightmapFile.View())
                               : Result<void>::Failure(settings.Error());
    if (!read) {
        Log::Error(LogTerrainEditor, "The gizmo heightmap file setting could not be read: {Error}",
                   ErrorCodeName(read.Error()));
    }

    return read.IsOk();
}

} // namespace

// --- 가져오기

void TerrainEditMode::ChooseRegionFile(StringView file) noexcept {
    KeepImportFolder(file);
    // 실패는 문서가 로그로 남긴다.
    (void)document_->SetRegionFile(file);
    modes_.RequestUpdate();
}

bool TerrainEditMode::CanImportRegionFile() const noexcept {
    if (kind_ != TerrainToolKind::CopyPaste || !modes_.CanEdit() || regionFile_.IsBusy() ||
        document_->History().IsOpen() || target_->Info() == nullptr) {
        return false;
    }

    String path(allocator_);
    return ReadRegionFilePath(*document_, path) && !path.IsEmpty();
}

void TerrainEditMode::ImportRegionFile() noexcept {
    FinishPress();
    // 대상이 사라졌으면 도구가 바뀐다.
    RefreshStale();
    String path(allocator_);
    if (!CanImportRegionFile() || !ReadRegionFilePath(*document_, path)) {
        return;
    }

    regionFile_.StartReading(path.View(), service_.FileFormats().FindHeight(path.View()));
    modes_.RequestUpdate();
}

void TerrainEditMode::UpdateRegionFile() noexcept {
    if (regionFile_.UpdateWriting(kind_ == TerrainToolKind::CopyPaste)) {
        modes_.RequestUpdate();
    }

    // 끄는 상자나 붙이던 누름의 복사본을 중간에 바꾸지 않는다.
    if (!regionFile_.IsReading() || document_->History().IsOpen() || IsChanging()) {
        return;
    }

    if (regionFile_.FinishReading()) {
        const bool isKept = KeepRegionFile();
        regionFile_.EndReading(isKept);
    }

    if (!regionFile_.IsReading()) {
        modes_.RequestUpdate();
    }
}

bool TerrainEditMode::KeepRegionFile() noexcept {
    if (!modes_.CanEdit()) {
        Log::Warning(LogTerrainEditor, "The heightmap file was not imported into the region gizmo "
                                       "because the level can no longer be edited");
        return false;
    }

    const Optional<TerrainRegionToolState> state = EnsureRegionPlaced()
                                                       ? TerrainRegionToolState::Read(*document_)
                                                       : Optional<TerrainRegionToolState>();
    if (!state) {
        Log::Warning(LogTerrainEditor, "The heightmap file was not imported because the region "
                                       "gizmo could not be placed on an edit layer of the terrain");
        return false;
    }

    // 뒤집은 상자의 크기는 음수다.
    const Vec3d& size = state->box.size;
    auto clip =
        regionFile_.MakeClip(Vec3d(math::Abs(size.x), math::Abs(size.y), math::Abs(size.z)));
    if (!clip) {
        Log::Error(LogTerrainEditor,
                   "The heightmap file could not be imported into the region gizmo: {Error}",
                   ErrorCodeName(clip.Error()));
        return false;
    }

    if (!KeepRegionClip(Move(clip.Value()))) {
        return false;
    }

    clipboard_.Write(*clip_);
    return true;
}

// --- 내보내기

bool TerrainEditMode::CanExportRegionFile() const noexcept {
    return kind_ == TerrainToolKind::CopyPaste && clip_ && modes_.CanEdit() &&
           !regionFile_.IsBusy();
}

void TerrainEditMode::ExportRegionFile(StringView file) noexcept {
    if (!CanExportRegionFile() || file.IsEmpty()) {
        return;
    }

    String path(allocator_);
    if (auto made = MakeTerrainExportPath(file, path); !made) {
        Log::Error(LogTerrainEditor, "The copied heights could not be written to {File}: {Error}",
                   file, ErrorCodeName(made.Error()));
        return;
    }

    KeepImportFolder(path.View());
    regionFile_.StartWriting(path.View(), service_.FileFormats().FindHeight(path.View()), *clip_);
    modes_.RequestUpdate();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
