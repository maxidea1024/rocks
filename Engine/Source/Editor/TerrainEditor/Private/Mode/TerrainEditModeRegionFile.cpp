// 지형 편집 모드의 Copy/Paste 상자의 파일(Docs/Design/Terrain 8.9.8절 "상자의 파일", 8.10.6절
// TN8e4).
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainRegionExport.h"
#include "../Layers/TerrainLayerInfoAssets.h"
#include "../TerrainEditorLog.h"
#include "TerrainEditText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/Region/TerrainRegionClip.h>

namespace rocks {

// --- 가져오기

void TerrainEditMode::ChooseRegionFile(StringView file) noexcept {
    KeepImportFolder(file);
    regionFile_.ForgetNotice();
    // 실패는 문서가 로그로 남긴다.
    (void)document_->SetRegionFile(file);
    modes_.RequestUpdate();
}

bool TerrainEditMode::CanImportRegionFile() const noexcept {
    if (kind_ != TerrainToolKind::CopyPaste || !modes_.CanEdit() || regionFile_.IsBusy() ||
        document_->History().IsOpen() || target_->Info() == nullptr) {
        return false;
    }

    return ReadRegionFiles().HasEveryFile();
}

void TerrainEditMode::ImportRegionFile() noexcept {
    FinishPress();
    // 대상이 사라졌으면 도구가 바뀐다.
    RefreshStale();
    if (!CanImportRegionFile()) {
        return;
    }

    modes_.RequestUpdate();
    TerrainTransferSelection wanted = ReadRegionFiles();
    if (wanted.HasSharedLayerInfo()) {
        regionFile_.RefuseSharedLayerInfo();
        return;
    }

    regionFile_.StartReading(Move(wanted));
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
        Log::Warning(LogTerrainEditor, "The files were not imported into the region gizmo because "
                                       "the level can no longer be edited");
        return false;
    }

    const Optional<TerrainRegionToolState> state = EnsureRegionPlaced()
                                                       ? TerrainRegionToolState::Read(*document_)
                                                       : Optional<TerrainRegionToolState>();
    if (!state) {
        Log::Warning(LogTerrainEditor, "The files were not imported because the region gizmo "
                                       "could not be placed on an edit layer of the terrain");
        return false;
    }

    // 뒤집은 상자의 크기는 음수다.
    const Vec3d& size = state->box.size;
    auto clip =
        regionFile_.MakeClip(Vec3d(math::Abs(size.x), math::Abs(size.y), math::Abs(size.z)));
    if (!clip) {
        Log::Error(LogTerrainEditor,
                   "The files could not be imported into the region gizmo: {Error}",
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

Result<void> TerrainEditMode::CollectRegionExport(TerrainRegionExport& out) const noexcept {
    out = {};
    if (!CanExportRegionFile()) {
        return Result<void>::Success();
    }

    Array<TerrainFileLayer> layers(allocator_);
    auto collected = CollectFileLayers(layers);
    if (collected) {
        collected = out.items.TryPushBack({});
    }

    for (usize index = 0; collected && index < clip_->layers.Size(); ++index) {
        const TerrainRegionClipLayer& copied = clip_->layers[index];
        // 지형의 칠 layer가 모두 들어 있다. 칠하지 않은 것까지 묻지 않는다.
        if (copied.weights.IsEmpty()) {
            continue;
        }

        TerrainRegionExport::Item item;
        item.layerInfo = copied.layerInfo;
        collected = ReadRegionLayerName(copied.layerInfo, layers.View(), item.name);
        if (collected) {
            collected = out.items.TryPushBack(Move(item));
        }
    }

    if (!collected) {
        out = {};
        return collected;
    }

    out.clipId = clip_->id;
    return collected;
}

Result<void> TerrainEditMode::ReadRegionLayerName(const AssetId& layerInfo,
                                                  Span<const TerrainFileLayer> layers,
                                                  String& out) const noexcept {
    for (const TerrainFileLayer& layer : layers) {
        if (layer.layerInfo == layerInfo) {
            return out.TryAssign(layer.IsVisibility() ? TerrainFileLayer::VisibilityName
                                                      : layer.text.View());
        }
    }

    // 다른 지형에서 복사한 것이다.
    if (editor::EditorAssetSession* assets = services_->assets;
        assets != nullptr && assets->IsOpen()) {
        const TerrainLayerInfoAssets infos(*assets, preferences_->ProjectSettings());
        auto named = infos.ReadName(layerInfo, out);
        if (named || named.Error() == ErrorCode::OutOfMemory) {
            return named;
        }
    }

    constexpr usize AssetIdBytes = 36;
    StringBuilder<AssetIdBytes> text(allocator_);
    auto made = text.TryAppendFormat("{}", layerInfo);
    return made ? out.TryAssign(text.View()) : Move(made);
}

bool TerrainEditMode::CheckRegionExport(const TerrainRegionExport& wanted) noexcept {
    if (!CanExportRegionFile() || wanted.items.IsEmpty()) {
        return false;
    }

    if (!(wanted.clipId == clip_->id)) {
        regionFile_.RefuseChangedClip();
        modes_.RequestUpdate();
        return false;
    }

    return true;
}

void TerrainEditMode::ExportRegionFiles(const TerrainRegionExport& wanted) noexcept {
    if (!CheckRegionExport(wanted)) {
        return;
    }

    modes_.RequestUpdate();
    KeepImportFolder(wanted.items[wanted.items.Size() - 1].path.View());
    regionFile_.StartWriting(wanted, *clip_);
}

// --- 알림

Optional<TerrainEditNotice> TerrainEditMode::RegionFileNotice() const noexcept {
    Optional<TerrainEditNotice> notice = regionFile_.Notice();
    if (notice || kind_ != TerrainToolKind::CopyPaste) {
        return notice;
    }

    const TerrainTransferSelection selection = ReadRegionFiles();
    if (!selection.layers.IsEmpty() && !selection.HasEveryFile()) {
        // 하나라도 체크했으면 빠진 파일로 단추가 꺼져 있다.
        notice = TerrainEditNotice{.kind = ui::NoticeKind::Info,
                                   .message = TerrainRegionMissingFileText()};
    }

    return notice;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
