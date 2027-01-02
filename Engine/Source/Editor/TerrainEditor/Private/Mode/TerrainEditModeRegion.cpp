// 지형 편집 모드의 Copy/Paste 도구: 상자의 자리, 복사와 붙이기, 클립보드(Docs/Design/Terrain
// 8.9.7절).
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/TerrainLayerInfoAssets.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainPasteEffect.h"
#include "../Tools/TerrainToolTransaction.h"
#include "TerrainLayerBlock.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Rect.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionCopy.h>
#include <TerrainTools/Region/TerrainRegionFrame.h>
#include <TerrainTools/Region/TerrainRegionPlacement.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainCreateTargetLayer.h>
#include <World/World.h>

namespace rocks {

namespace {

// 도구 설정의 undo 메뉴에 보이는 이름이다.
constexpr StringView RegionFitTitle("Fit Gizmo to Selected Regions");
constexpr StringView RegionHeightsTitle("Fit Height Values to Gizmo Size");
constexpr StringView RegionSnapTitle("Change Region Gizmo Snap");

void WarnRegion(StringView what, ErrorCode error) noexcept {
    Log::Warning(LogTerrainEditor, "The region gizmo could not be {What}: {Error}", what,
                 ErrorCodeName(error));
}

Optional<TerrainBrushSpace> RegionSpace(const TerrainToolTarget& target) noexcept {
    TerrainWorldSubsystem* subsystem = target.Subsystem();
    return subsystem != nullptr ? TerrainBrushSpace::Of(*subsystem, target.TerrainGuid())
                                : Optional<TerrainBrushSpace>();
}

// info의 칠 layer 가운데 하나가 layerInfo를 쓰는지다.
bool RegionHasLayerInfo(const TerrainInfo& info, const AssetId& layerInfo) noexcept {
    for (usize index = 0; index < info.LayerCount(); ++index) {
        if (info.LayerAt(index).layerInfo == layerInfo) {
            return true;
        }
    }

    return false;
}

// 처음 만나는 component의 정점이다. component가 없으면 비어 있다.
IntRect FirstRegionVertices(const TerrainBrushSpace& space) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    const auto listed = space.info->ComponentsInRowMajorOrder(components);
    const Optional<IntVec2> key = listed && !components.IsEmpty()
                                      ? space.info->ComponentKey(components[0])
                                      : Optional<IntVec2>();
    if (!key) {
        return IntRect{};
    }

    const IntVec2 first(key->x * space.quads, key->y * space.quads);
    return IntRect(first, IntVec2(first.x + space.quads + 1, first.y + space.quads + 1));
}

} // namespace

// --- 상자의 자리

Optional<TerrainRegionBox> TerrainEditMode::DefaultRegion() const noexcept {
    const Guid layer = target_->EditLayer();
    const Optional<TerrainBrushSpace> space =
        layer == Guid{} ? Optional<TerrainBrushSpace>() : RegionSpace(*target_);
    if (!space) {
        return {};
    }

    World& world = target_->GetWorld();
    auto fitted = TerrainRegionPlacement::Fit(world, target_->TerrainGuid(), layer,
                                              TerrainRegionPlacement::DefaultVertices(*space));
    if (!fitted && fitted.Error() == ErrorCode::NotFound) {
        // 가운데가 빈 지형이다.
        if (const IntRect first = FirstRegionVertices(*space); !first.IsEmpty()) {
            fitted = TerrainRegionPlacement::Fit(world, target_->TerrainGuid(), layer, first);
        }
    }

    if (!fitted) {
        WarnRegion("placed", fitted.Error());
        return {};
    }

    TerrainRegionBox box = fitted.Value();
    if (clip_) {
        box.size = clip_->size;
    }

    return box;
}

bool TerrainEditMode::EnsureRegionPlaced() noexcept {
    const Optional<TerrainRegionToolState> state = TerrainRegionToolState::Read(*document_);
    if (!state || state->isPlaced) {
        return state.HasValue();
    }

    const Optional<TerrainRegionBox> box = DefaultRegion();
    if (!box) {
        return false;
    }

    auto placed = document_->PlaceRegion(*box, state->heights);
    if (!placed) {
        WarnRegion("placed", placed.Error());
    }

    return placed.IsOk();
}

void TerrainEditMode::ResetRegion() noexcept {
    if (auto placed = document_->PlaceRegion({}, {}); !placed) {
        WarnRegion("reset", placed.Error());
        return;
    }

    if (kind_ == TerrainToolKind::CopyPaste) {
        (void)EnsureRegionPlaced();
    }
}

void TerrainEditMode::ResetDistantRegion() noexcept {
    const Optional<TerrainRegionToolState> state = TerrainRegionToolState::Read(*document_);
    const Optional<TerrainBrushSpace> space =
        state && state->isPlaced ? RegionSpace(*target_) : Optional<TerrainBrushSpace>();
    if (!space) {
        return;
    }

    const auto frame = TerrainRegionFrame::Of(state->box, *space);
    if (!frame || frame.Value().Vertices(space->extent).IsEmpty()) {
        ResetRegion();
    }
}

void TerrainEditMode::SetRegionSnap(TerrainRegionSnap snap) noexcept {
    const Optional<TerrainRegionToolState> state = modes_.CanEdit() && !region_->IsDragging()
                                                       ? TerrainRegionToolState::Read(*document_)
                                                       : Optional<TerrainRegionToolState>();
    if (!state) {
        return;
    }

    const Optional<TerrainRegionBox> snapped =
        state->isPlaced ? region_->Snapped(state->box, snap) : Optional<TerrainRegionBox>();
    // 실패는 문서가 로그로 남긴다.
    (void)document_->SetRegionSnap(snap, snapped ? &*snapped : nullptr, RegionSnapTitle);
}

bool TerrainEditMode::CanFitRegion() const noexcept {
    return kind_ == TerrainToolKind::CopyPaste && modes_.CanEdit() &&
           (HasSelectedRegion() || SelectedComponentCount() > 0);
}

Optional<TerrainRegionBox> TerrainEditMode::SelectedRegion() const noexcept {
    const TerrainInfo* info = target_->Info();
    if (info == nullptr) {
        return {};
    }

    const auto vertices = TerrainRegionPlacement::SelectedVertices(*info);
    if (!vertices) {
        WarnRegion("fitted", vertices.Error());
        return {};
    }

    if (vertices.Value().IsEmpty()) {
        return {};
    }

    const auto fitted = TerrainRegionPlacement::Fit(target_->GetWorld(), target_->TerrainGuid(),
                                                    target_->EditLayer(), vertices.Value());
    if (!fitted) {
        WarnRegion("fitted", fitted.Error());
        return {};
    }

    return fitted.Value();
}

void TerrainEditMode::FitRegion() noexcept {
    if (!CanFitRegion() || region_->IsDragging()) {
        return;
    }

    FinishPress();
    // 실패는 문서가 로그로 남긴다.
    if (const Optional<TerrainRegionBox> box = SelectedRegion()) {
        (void)document_->SetRegionBox(*box, RegionFitTitle);
    }
}

// --- 복사본

bool TerrainEditMode::UsesRegionCommands() const noexcept {
    const bool isUsed = kind_ == TerrainToolKind::Select || IsTerrainMaskTool(kind_) ||
                        kind_ == TerrainToolKind::CopyPaste;
    return isUsed && target_->Info() != nullptr;
}

bool TerrainEditMode::KeepRegionClip(SharedPtr<const TerrainRegionClip>&& clip,
                                     const Vec3d* size) noexcept {
    const Optional<TerrainRegionToolState> state = TerrainRegionToolState::Read(*document_);
    if (!state) {
        return false;
    }

    TerrainRegionBox box = state->isPlaced ? state->box : TerrainRegionBox{};
    if (state->isPlaced && size != nullptr) {
        box.size = *size;
    }

    // 앞 복사본에 맞춘 높이 값이 남으면 새 복사본이 어긋난다. 상자를 고치지 못했는데 복사본만
    // 바꾸어도 마찬가지라 상자를 먼저 고친다.
    if (auto placed = document_->PlaceRegion(box, {}); !placed) {
        WarnRegion("matched to the copied region", placed.Error());
        return false;
    }

    clip_ = Move(clip);
    // 읽던 파일이 나중에 이 복사본을 덮지 않는다. 앞에 읽은 파일의 알림도 이 복사본의 것이 아니다.
    regionFile_.Forget();
    modes_.RequestUpdate();
    return true;
}

void TerrainEditMode::ImportRegion() noexcept {
    SharedPtr<const TerrainRegionClip> clip = clipboard_.TakeNew(clip_.Get());
    if (!clip) {
        return;
    }

    // 아직 놓지 않은 상자는 놓을 때 복사본의 크기로 놓는다. 받지 못한 것은 다음에 다시 받는다.
    const Vec3d size = clip->size;
    (void)KeepRegionClip(Move(clip), &size);
}

void TerrainEditMode::CopyRegion(bool fitsSelection) noexcept {
    FinishPress();
    // 남은 병합을 먼저 한다. 대상이 사라졌으면 도구가 바뀐다.
    RefreshStale();
    if (!UsesRegionCommands() || !modes_.CanEdit() || region_->IsDragging()) {
        return;
    }

    if (!EnsureRegionPlaced()) {
        Log::Warning(LogTerrainEditor, "Nothing was copied because the region gizmo could not be "
                                       "placed on an edit layer of the terrain");
        return;
    }

    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    const Optional<TerrainRegionToolState> state =
        values ? TerrainRegionToolState::Read(*document_) : Optional<TerrainRegionToolState>();
    if (!state) {
        return;
    }

    const Optional<TerrainRegionBox> fitted =
        fitsSelection ? SelectedRegion() : Optional<TerrainRegionBox>();
    const TerrainRegionBox box = fitted ? *fitted : state->box;
    auto copied =
        CopyTerrainRegion(target_->GetWorld(), target_->TerrainGuid(), target_->EditLayer(), box,
                          {.usesRegion = values->sculpt.usesRegion,
                           .copiesAllLayers = values->region.copiesAllLayers});
    if (!copied) {
        Log::Error(LogTerrainEditor, "The terrain region could not be copied: {Error}",
                   ErrorCodeName(copied.Error()));
        return;
    }

    if (!copied.Value()) {
        Log::Warning(LogTerrainEditor,
                     "Nothing was copied because the region gizmo covers no terrain");
        return;
    }

    if (!KeepRegionClip(Move(copied.Value()))) {
        return;
    }

    if (fitted) {
        (void)document_->SetRegionBox(*fitted, RegionFitTitle);
    }

    clipboard_.Write(*clip_);
    (void)SetTool(TerrainToolKind::CopyPaste);
    RefreshBrush();
}

void TerrainEditMode::FitRegionHeights() noexcept {
    if (kind_ != TerrainToolKind::CopyPaste || !clip_ || !modes_.CanEdit() ||
        region_->IsDragging()) {
        return;
    }

    FinishPress();
    const Optional<TerrainRegionHeightFit> heights = clip_->FitHeights();
    if (!heights) {
        Log::Warning(LogTerrainEditor,
                     "The copied heights are all the same, so there is nothing to fit");
        return;
    }

    (void)document_->SetRegionHeights(*heights, RegionHeightsTitle);
}

void TerrainEditMode::ClearCopiedRegion() noexcept {
    if (kind_ != TerrainToolKind::CopyPaste || !clip_ || !modes_.CanEdit() ||
        region_->IsDragging()) {
        return;
    }

    FinishPress();
    if (!KeepRegionClip({})) {
        return;
    }

    clipboard_.Clear();
    RefreshBrush();
}

// --- 붙이기

Result<void>
TerrainEditMode::CollectPasteFills(Array<TerrainCreateTargetLayer>& out) const noexcept {
    const TerrainInfo* info = target_->Info();
    editor::EditorAssetSession* session = services_->assets;
    const NamePool* names = target_->GetWorld().Objects().Names();
    if (info == nullptr || session == nullptr || !session->IsOpen() || names == nullptr) {
        return Result<void>::Success();
    }

    const TerrainLayerInfoAssets assets(*session, preferences_->ProjectSettings());
    String text(allocator_);
    for (const TerrainRegionClipLayer& copied : clip_->layers) {
        if (copied.layerInfo == EngineTerrainHoleLayerId || !assets.Exists(copied.layerInfo)) {
            continue;
        }

        if (auto read = assets.ReadName(copied.layerInfo, text); !read) {
            if (read.Error() == ErrorCode::OutOfMemory) {
                return read;
            }

            continue;
        }

        const Result<Name> name = names->TryFind(text.View());
        const TerrainInfoLayer* layer = name ? info->FindLayer(name.Value()) : nullptr;
        if (layer == nullptr || !layer->layerInfo.IsNull() ||
            RegionHasLayerInfo(*info, copied.layerInfo)) {
            continue;
        }

        // 이름이 같은 것이 여럿이면 앞의 것이다. 뒤의 것은 붙일 때 이미 채워져 건너뛴다.
        if (auto kept = out.TryPushBack({.name = layer->layerName, .layerInfo = copied.layerInfo});
            !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<UniquePtr<TerrainPasteEffect>> TerrainEditMode::MakePasteEffect() noexcept {
    using Made = Result<UniquePtr<TerrainPasteEffect>>;
    const Optional<TerrainRegionToolState> state = TerrainRegionToolState::Read(*document_);
    if (!state || !state->isPlaced || !clip_) {
        return Made::Failure(ErrorCode::NotReady);
    }

    TerrainRegionPasteOptions options;
    options.box = state->box;
    options.heights = state->heights;
    options.mode = state->values.pasteMode;
    Array<TerrainCreateTargetLayer> fills(allocator_);
    if (auto collected = CollectPasteFills(fills); !collected) {
        return Made::Failure(collected.Error());
    }

    return UniquePtr<TerrainPasteEffect>::TryMake(allocator_, *target_, clip_, options,
                                                  Move(fills));
}

TerrainEditBlock TerrainEditMode::PasteBlock() const noexcept {
    // 붓의 그림은 쓰지 않는다.
    const TerrainEditBlock block = Block();
    if (block != TerrainEditBlock::None && block != TerrainEditBlock::NoBrushImage) {
        return block;
    }

    if (const TerrainEditBlock owner = TerrainOwnerBlock(*target_);
        owner != TerrainEditBlock::None) {
        return owner;
    }

    const TerrainEditBlock layer = LayerBlock();
    if (layer != TerrainEditBlock::None) {
        return layer;
    }

    return clip_ ? TerrainEditBlock::None : TerrainEditBlock::NoCopiedRegion;
}

void TerrainEditMode::PasteRegion(const ui::Element& from) noexcept {
    FinishPress();
    RefreshStale();
    if (!UsesRegionCommands() || !modes_.CanEdit() || region_->IsDragging()) {
        return;
    }

    ImportRegion();
    if (const TerrainEditBlock block = PasteBlock(); block != TerrainEditBlock::None) {
        prompter_->ShowBlocked(from, services_->shaper, block);
        return;
    }

    const Optional<TerrainToolPreferences::Values> values =
        EnsureRegionPlaced() ? ReadValues() : Optional<TerrainToolPreferences::Values>();
    if (!values) {
        return;
    }

    auto effect = MakePasteEffect();
    if (!effect) {
        Log::Error(LogTerrainEditor, "The terrain region could not be pasted: {Error}",
                   ErrorCodeName(effect.Error()));
        return;
    }

    // 지금 붓과 상관없이 상자 전체다.
    TerrainStrokeBrush brush = MakeBrush(*values);
    brush.kind = TerrainBrushKind::Region;
    TerrainToolTransaction transaction(*target_, effect.Value()->Title());
    const auto paste = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        return effect.Value()->Apply({.values = values->sculpt,
                                      .paint = values->paint,
                                      .brush = brush,
                                      .positions = {},
                                      .seconds = 0.0},
                                     sink);
    };
    if (auto pasted = transaction.Run(TerrainToolTransaction::Edit::CreateLambda(paste)); !pasted) {
        // 다른 편집에 막혀 열지 못한 것은 Transaction이 이미 알렸다.
        if (transaction.IsOpen() || pasted.Error() != ErrorCode::Busy) {
            Log::Error(LogTerrainEditor, "\"{Title}\" failed and was undone: {Error}",
                       effect.Value()->Title(), ErrorCodeName(pasted.Error()));
        }

        transaction.Cancel();
        return;
    }

    transaction.Close();
    (void)SetTool(TerrainToolKind::CopyPaste);
}

// --- 편집 명령

editor::EditorModeEditState
TerrainEditMode::EditCommandState(editor::EditorModeEdit edit) const noexcept {
    if (kind_ == TerrainToolKind::Splines) {
        return SplineCommandState(edit);
    }

    if (kind_ == TerrainToolKind::ScriptBrush) {
        return editor::EditorModeEditState::Skip; // 고른 brush는 레벨 편집기가 다룬다
    }

    switch (edit) {
    case editor::EditorModeEdit::Cut:
        return editor::EditorModeEditState::Halt;
    case editor::EditorModeEdit::Copy:
    case editor::EditorModeEdit::Paste:
        return UsesRegionCommands() ? editor::EditorModeEditState::Process
                                    : editor::EditorModeEditState::Skip;
    case editor::EditorModeEdit::Delete:
    case editor::EditorModeEdit::Duplicate:
        break;
    }

    return editor::EditorModeEditState::Skip;
}

void TerrainEditMode::RunEditCommand(editor::EditorModeEdit edit,
                                     const ui::Element& from) noexcept {
    if (kind_ == TerrainToolKind::Splines) {
        RunSplineCommand(edit, from);
    } else if (edit == editor::EditorModeEdit::Copy) {
        CopyRegion(true);
    } else if (edit == editor::EditorModeEdit::Paste) {
        PasteRegion(from);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
