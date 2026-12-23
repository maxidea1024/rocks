// 칠 layer 목록을 바꾸는 명령(Docs/Design/Terrain 8.10.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditText.h"
#include "../Mode/TerrainLayerBlock.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainLayerInfoFolder.h"
#include "../Tools/TerrainToolPreferences.h"
#include "../Tools/TerrainToolTarget.h"
#include "TerrainLayerInfoAssets.h"
#include "TerrainLayerInfoNames.h"
#include "TerrainLayerOrdering.h"
#include "TerrainPaintLayerEditing.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainInfoLayer.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView LayerAddTitle("Create a Target Layer");
constexpr StringView LayerMaterialsTitle("Create Target Layers from Assigned Materials");
constexpr StringView LayerAutoFillTitle("Auto-Fill Target Layer Assets");
constexpr StringView LayerRenameTitle("Rename Target Layer");
constexpr StringView LayerFillTitle("Filling Terrain Layer");
constexpr StringView LayerAssignTitle("Assigning Asset to Target Layer");
constexpr StringView LayerCreateInfoTitle("Creating New Terrain Layer");
constexpr StringView LayerRemoveTitle("Delete Layer");
constexpr StringView LayerSubtractiveTitle("Set Target Layer Subtractive Blend");
constexpr StringView LayerOrderTitle("Change Target Layer Sort Order");
constexpr StringView LayerMoveTitle("Reorder Target Layer");
constexpr usize LayerTitleBytes = 128;
constexpr usize LayerFolderBytes = 256;

// layer에 넣을 layer info다.
struct LayerInfoChange {
    Name layer{};
    AssetId layerInfo{};
};

// 겹치거나 엔진이 쓰는 layer info라 넣지 못한 layer를 알린다.
void LayerWarnSkipped(StringView layer, const AssetId& layerInfo) noexcept {
    Log::Warning(LogTerrainEditor,
                 "Auto-fill skipped target layer {Layer}: layer info {Asset} cannot be used for it",
                 layer, layerInfo);
}

Result<void> LayerDone(const Result<bool>& changed) noexcept {
    return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
}

} // namespace

TerrainPaintLayerEditing::TerrainPaintLayerEditing(TerrainToolTarget& target,
                                                   const TerrainToolDocument& document,
                                                   const TerrainToolPreferences& preferences,
                                                   TerrainEditorWorldService& service,
                                                   editor::EditorAssetSession* assets,
                                                   const editor::EditorLevelSession* levels,
                                                   Calls&& calls) noexcept
    : target_(target), document_(document), preferences_(preferences), assets_(assets),
      levels_(levels), materialLayers_(target, service), calls_(Move(calls)) {
}

// --- 명령

bool TerrainPaintLayerEditing::Add() noexcept {
    if (!Begin()) {
        return false;
    }

    Name added{};
    const auto edit = [&](TerrainChangeSink&) noexcept -> Result<void> {
        auto name = MakeTerrainTargetLayerName(target_.GetWorld(), Owner());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        added = name.Value();
        const TerrainCreateTargetLayer layer{.name = added, .layerInfo = {}};
        return AddTerrainTargetLayers(target_.GetWorld(), Owner(),
                                      Span<const TerrainCreateTargetLayer>(&layer, 1));
    };
    const bool changed = Run(LayerAddTitle, TerrainToolTransaction::Edit::CreateLambda(edit));
    if (changed) {
        target_.SetPaintLayer(added);
    }

    return End(changed);
}

bool TerrainPaintLayerEditing::AddFromMaterials() noexcept {
    if (!Begin()) {
        return false;
    }

    Array<Name> names(TerrainAllocator());
    Array<TerrainCreateTargetLayer> layers(TerrainAllocator());
    Result<void> collected = CollectMaterialNames(names);
    for (const Name name : names) {
        if (collected) {
            collected = layers.TryPushBack({.name = name, .layerInfo = {}});
        }
    }

    if (!collected) {
        return End(Fail(LayerMaterialsTitle, collected.Error(), TerrainLayerFailedText()));
    }

    if (layers.IsEmpty()) {
        return End(Refuse(TerrainNoMaterialLayersText()));
    }

    const auto edit = [&](TerrainChangeSink&) noexcept {
        return AddTerrainTargetLayers(target_.GetWorld(), Owner(), layers.View());
    };
    return End(Run(LayerMaterialsTitle, TerrainToolTransaction::Edit::CreateLambda(edit)));
}

bool TerrainPaintLayerEditing::AutoFill(const TerrainAutoFillOptions& options) noexcept {
    if (!Begin()) {
        return false;
    }

    String folder(TerrainAllocator());
    const Result<void> found = assets_ != nullptr && assets_->IsOpen()
                                   ? ReadFolder(folder)
                                   : Result<void>::Failure(ErrorCode::NotReady);
    if (!found) {
        return End(Fail(LayerAutoFillTitle, found.Error(), TerrainLayerFailedText()));
    }

    // 에셋을 만드는 동안 색인을 빌리지 않도록 먼저 모은다.
    const TerrainLayerInfoAssets assets(*assets_, preferences_.ProjectSettings());
    Array<LayerInfoChange> layers(TerrainAllocator());
    const TerrainInfo& info = *target_.Info();
    for (usize index = 0; index < info.LayerCount(); ++index) {
        const TerrainInfoLayer& layer = info.LayerAt(index);
        const bool isTaken = !options.includesAssigned && !layer.layerInfo.IsNull() &&
                             assets.Exists(layer.layerInfo);
        if (isTaken || Find(layer.layerName) == nullptr) {
            continue;
        }

        if (auto kept =
                layers.TryPushBack({.layer = layer.layerName, .layerInfo = layer.layerInfo});
            !kept) {
            return End(Fail(LayerAutoFillTitle, kept.Error(), TerrainLayerFailedText()));
        }
    }

    Array<LayerInfoChange> changes(TerrainAllocator());
    bool hasFailed = false;
    for (const LayerInfoChange& layer : layers) {
        auto prepared = Prepare(assets, layer.layer, folder.View(), options.createsMissing);
        if (!prepared) {
            hasFailed = true;
            continue;
        }

        const AssetId& layerInfo = prepared.Value();
        if (layerInfo.IsNull() || layerInfo == layer.layerInfo) {
            continue;
        }

        if (auto kept = changes.TryPushBack({.layer = layer.layer, .layerInfo = layerInfo});
            !kept) {
            return End(Fail(LayerAutoFillTitle, kept.Error(), TerrainLayerFailedText()));
        }
    }

    bool changed = false;
    if (!changes.IsEmpty()) {
        const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
            World& world = target_.GetWorld();
            for (const LayerInfoChange& change : changes) {
                // 앞의 layer가 바뀌면 달라지므로 넣기 바로 전에 본다.
                auto refusal =
                    CheckTerrainTargetLayerInfo(world, Owner(), change.layer, change.layerInfo);
                if (!refusal) {
                    return Result<void>::Failure(refusal.Error());
                }

                if (refusal.Value() != TerrainTargetLayerRefusal::None) {
                    String name(TerrainAllocator());
                    (void)ReadName(change.layer, name);
                    LayerWarnSkipped(name.View(), change.layerInfo);
                    hasFailed = true;
                    continue;
                }

                auto assigned =
                    SetTerrainTargetLayerInfo(world, Owner(), change.layer, change.layerInfo, sink);
                if (!assigned) {
                    return Result<void>::Failure(assigned.Error());
                }

                changed = changed || assigned.Value();
            }

            return Result<void>::Success();
        };
        if (!Run(LayerAutoFillTitle, TerrainToolTransaction::Edit::CreateLambda(edit))) {
            return End(false);
        }
    }

    if (hasFailed) {
        (void)Refuse(TerrainAutoFillPartialText());
    } else if (changes.IsEmpty()) {
        notice_ = TerrainEditNotice{.kind = ui::NoticeKind::Info,
                                    .message = layers.IsEmpty()
                                                   ? TerrainAutoFillAssignedText()
                                                   : TerrainAutoFillNothingText(folder.View())};
    }

    return End(changed);
}

bool TerrainPaintLayerEditing::Rename(Name layer, StringView newName) noexcept {
    if (!Begin()) {
        return false;
    }

    World& world = target_.GetWorld();
    auto refusal = CheckTerrainTargetLayerName(world, Owner(), newName, layer);
    if (!refusal) {
        return End(Fail(LayerRenameTitle, refusal.Error(), TerrainLayerFailedText()));
    }

    if (refusal.Value() != TerrainTargetLayerRefusal::None) {
        return End(Refuse(TerrainTargetLayerRefusalText(refusal.Value())));
    }

    const bool isCurrent =
        target_.PaintLayer() != nullptr && target_.PaintLayer()->layerName == layer;
    Name renamed{};
    bool changed = false;
    const auto edit = [&](TerrainChangeSink&) noexcept -> Result<void> {
        // 검사가 이름 pool이 있음을 보았다.
        auto name = world.Objects().Names()->TryIntern(newName);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        renamed = name.Value();
        auto done = RenameTerrainTargetLayer(world, Owner(), layer, renamed);
        changed = done && done.Value();
        return LayerDone(done);
    };
    changed = Run(LayerRenameTitle, TerrainToolTransaction::Edit::CreateLambda(edit)) && changed;
    if (changed && isCurrent) {
        target_.SetPaintLayer(renamed);
    }

    return End(changed);
}

bool TerrainPaintLayerEditing::Fill(Name layer) noexcept {
    return Begin() && End(RunWeights(LayerFillTitle, layer, true));
}

bool TerrainPaintLayerEditing::Clear(Name layer) noexcept {
    if (!Begin()) {
        return false;
    }

    StringBuilder<LayerTitleBytes> title(TerrainAllocator());
    AppendClearTitle(title);
    return End(RunWeights(title.View(), layer, false));
}

bool TerrainPaintLayerEditing::Assign(Name layer, const AssetId& layerInfo) noexcept {
    if (!Begin()) {
        return false;
    }

    if (!layerInfo.IsNull()) {
        String name(TerrainAllocator());
        const Result<void> read = assets_ != nullptr && assets_->IsOpen()
                                      ? ReadName(layer, name)
                                      : Result<void>::Failure(ErrorCode::NotReady);
        auto isNamed = read ? TerrainLayerInfoAssets(*assets_, preferences_.ProjectSettings())
                                  .IsNamed(layerInfo, name.View())
                            : Result<bool>::Failure(read.Error());
        if (!isNamed) {
            return End(Fail(LayerAssignTitle, isNamed.Error(), TerrainLayerFailedText()));
        }

        if (!isNamed.Value()) {
            return End(Refuse(TerrainLayerInfoMismatchText()));
        }
    }

    return End(RunAssign(LayerAssignTitle, layer, layerInfo));
}

bool TerrainPaintLayerEditing::ClearHeights() noexcept {
    return Begin() && End(RunClear(TerrainEditLayerClearTargets::Heightmap));
}

bool TerrainPaintLayerEditing::ClearHoles() noexcept {
    return Begin() && End(RunClear(TerrainEditLayerClearTargets::Visibility));
}

bool TerrainPaintLayerEditing::SetSubtractive(Name layer, bool isSubtractive) noexcept {
    if (!Begin()) {
        return false;
    }

    const TerrainInfoLayer* found = Find(layer);
    if (const TerrainEditBlock block = InfoBlock(found, false); block != TerrainEditBlock::None) {
        return End(Refuse(TerrainEditBlockText(block)));
    }

    const AssetId layerInfo = found->layerInfo;
    bool changed = false;
    const auto edit = [&](TerrainChangeSink&) noexcept -> Result<void> {
        auto done = SetTerrainEditLayerSubtractive(target_.GetWorld(), Owner(), target_.EditLayer(),
                                                   layerInfo, isSubtractive);
        changed = done && done.Value();
        return LayerDone(done);
    };
    return End(Run(LayerSubtractiveTitle, TerrainToolTransaction::Edit::CreateLambda(edit)) &&
               changed);
}

bool TerrainPaintLayerEditing::SetOrder(TerrainTargetLayerOrder order, bool isDescending,
                                        Span<const Name> shown) noexcept {
    // shown은 보통 목록이 가진 값의 뷰다. Begin이 목록을 새로 만들 수 있으므로 먼저 옮겨 담는다.
    Array<Name> shownNames(TerrainAllocator());
    const Result<void> copied = shownNames.TryAppend(shown);
    if (!Begin()) {
        return false;
    }

    TerrainTargetLayerOrdering ordering;
    Result<void> ready =
        !copied ? Result<void>::Failure(copied.Error())
                : ReadTerrainTargetLayerOrdering(target_.GetWorld(), Owner(), ordering);
    ordering.order = order;
    ordering.isDescending = isDescending;
    if (ready && order == TerrainTargetLayerOrder::Custom && ordering.names.IsEmpty()) {
        ready = ordering.names.TryAppend(shownNames);
    }

    return End(ready ? RunOrdering(LayerOrderTitle, ordering)
                     : Fail(LayerOrderTitle, ready.Error(), TerrainLayerFailedText()));
}

bool TerrainPaintLayerEditing::MoveLayer(Name layer, Name target, Span<const Name> shown) noexcept {
    // 제자리에 놓으면 바뀌지 않는다. 저장된 차례를 보이는 차례로 덮지 않는다.
    if (layer == target) {
        return false;
    }

    Array<Name> shownNames(TerrainAllocator());
    const Result<void> copied = shownNames.TryAppend(shown);
    if (!Begin()) {
        return false;
    }

    TerrainTargetLayerOrdering ordering;
    Result<void> ready =
        !copied ? Result<void>::Failure(copied.Error())
                : ReadTerrainTargetLayerOrdering(target_.GetWorld(), Owner(), ordering);
    ordering.order = TerrainTargetLayerOrder::Custom;
    if (ready) {
        ready = TerrainLayerOrdering::Move(shownNames.View(), layer, target, ordering.names);
    }

    return End(ready ? RunOrdering(LayerMoveTitle, ordering)
                     : Fail(LayerMoveTitle, ready.Error(), TerrainLayerFailedText()));
}

AssetId TerrainPaintLayerEditing::CreateLayerInfo(Name layer) noexcept {
    return Begin() ? RunCreateInfo(layer, StringView()) : AssetId{};
}

AssetId TerrainPaintLayerEditing::CreateLayerInfoAt(Name layer, StringView path) noexcept {
    return Begin() ? RunCreateInfo(layer, path) : AssetId{};
}

bool TerrainPaintLayerEditing::Remove(Name layer) noexcept {
    if (!Begin()) {
        return false;
    }

    const auto edit = [&](TerrainChangeSink& sink) noexcept {
        return RemoveTerrainTargetLayer(target_.GetWorld(), Owner(), layer, sink);
    };
    return End(Run(LayerRemoveTitle, TerrainToolTransaction::Edit::CreateLambda(edit)));
}

// --- 읽기

Text TerrainPaintLayerEditing::NameProblem(StringView name, Name current) const noexcept {
    const ObjectHandle owner = Owner();
    auto refusal = owner.IsNull()
                       ? Result<TerrainTargetLayerRefusal>::Failure(ErrorCode::NotFound)
                       : CheckTerrainTargetLayerName(target_.GetWorld(), owner, name, current);
    return refusal ? TerrainTargetLayerRefusalText(refusal.Value()) : TerrainLayerFailedText();
}

Result<void> TerrainPaintLayerEditing::ReadFolder(String& out) const noexcept {
    auto folder = TerrainLayerInfoFolder::Read(document_, TerrainAllocator());
    if (!folder) {
        return Result<void>::Failure(folder.Error());
    }

    // 레벨이 없으면 빈 경로고, 정한 폴더가 있으면 레벨을 쓰지 않는다.
    String level(TerrainAllocator());
    if (levels_ != nullptr) {
        (void)levels_->LevelPath(level);
    }

    StringBuilder<LayerFolderBytes> path(TerrainAllocator());
    if (auto named = TerrainLayerInfoNames::AppendFolder(folder.Value(), level.View(), path);
        !named) {
        return named;
    }

    return out.TryAssign(path.View());
}

Result<void> TerrainPaintLayerEditing::CollectMaterialNames(Array<Name>& out) noexcept {
    out.Clear();
    auto names = materialLayers_.Names();
    if (!names) {
        return Result<void>::Failure(names.Error());
    }

    const TerrainInfo* info = target_.Info();
    for (const Name name : names.Value()) {
        if (info == nullptr || info->FindLayer(name) != nullptr) {
            continue;
        }

        if (auto added = out.TryPushBack(name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

TerrainEditBlock TerrainPaintLayerEditing::InfoBlock(const TerrainInfoLayer* layer,
                                                     bool canBeDeleted) const noexcept {
    if (layer == nullptr) {
        return TerrainEditBlock::NoPaintLayer;
    }

    // 에셋 세션이 없으면(시험) 지워졌는지 알 수 없다.
    const bool isKnown = assets_ != nullptr && assets_->IsOpen();
    const bool isDeleted =
        !canBeDeleted && isKnown &&
        !TerrainLayerInfoAssets(*assets_, preferences_.ProjectSettings()).Exists(layer->layerInfo);
    return layer->layerInfo.IsNull() || isDeleted ? TerrainEditBlock::NoLayerInfo
                                                  : TerrainEditBlock::None;
}

TerrainEditBlock TerrainPaintLayerEditing::FillBlock(Name layer) const noexcept {
    const TerrainEditBlock block = InfoBlock(Find(layer), false);
    return block != TerrainEditBlock::None ? block : TerrainLayerBlock(target_);
}

TerrainEditBlock TerrainPaintLayerEditing::ClearBlock(Name layer) const noexcept {
    const TerrainEditBlock block =
        layer.IsNone() ? TerrainEditBlock::None : InfoBlock(Find(layer), true);
    return block != TerrainEditBlock::None ? block : TerrainLayerBlock(target_);
}

Result<AssetId> TerrainPaintLayerEditing::Prepare(const TerrainLayerInfoAssets& assets, Name layer,
                                                  StringView folder,
                                                  bool createsMissing) const noexcept {
    String name(TerrainAllocator());
    if (auto read = ReadName(layer, name); !read) {
        return Result<AssetId>::Failure(read.Error());
    }

    auto found = assets.Find(name.View(), folder);
    if (!found) {
        Log::Error(LogTerrainEditor,
                   "The layer info of layer {Layer} could not be looked up in {Folder}: {Error}",
                   name.View(), folder, ErrorCodeName(found.Error()));
        return found;
    }

    return found.Value().IsNull() && createsMissing ? assets.Create(name.View(), folder)
                                                    : Move(found);
}

Result<void> TerrainPaintLayerEditing::CheckNoInfo(Name layer) const noexcept {
    const TerrainInfoLayer* current = Find(layer);
    if (current == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const TerrainLayerInfoAssets assets(*assets_, preferences_.ProjectSettings());
    return current->layerInfo.IsNull() || !assets.Exists(current->layerInfo)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::AlreadyExists);
}

ObjectHandle TerrainPaintLayerEditing::Owner() const noexcept {
    const TerrainInfo* info = target_.Info();
    return info != nullptr ? info->Owner() : ObjectHandle{};
}

const TerrainInfoLayer* TerrainPaintLayerEditing::Find(Name layer) const noexcept {
    const TerrainInfo* info = target_.Info();
    const TerrainInfoLayer* found = info != nullptr ? info->FindLayer(layer) : nullptr;
    return found != nullptr && found->layerInfo != EngineTerrainHoleLayerId ? found : nullptr;
}

Result<void> TerrainPaintLayerEditing::ReadName(Name name, String& out) const noexcept {
    NamePool* names = target_.GetWorld().Objects().Names();
    auto lease =
        names != nullptr ? names->Acquire(name) : Result<NameLease>::Failure(ErrorCode::NotReady);
    return lease ? out.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
}

// --- Transaction

bool TerrainPaintLayerEditing::Begin() noexcept {
    notice_ = {};
    if (const TerrainEditBlock block = calls_.begin.Execute(); block != TerrainEditBlock::None) {
        return End(Refuse(TerrainEditBlockText(block)));
    }

    // 에셋을 만들기 전에 본다. 그러지 않으면 넣지 못한 에셋이 남는다.
    if (target_.History().IsOpen()) {
        return End(Refuse(TerrainLayerBusyText()));
    }

    if (!target_.HasOwner()) {
        return End(Refuse(TerrainEditBlockText(
            target_.Info() != nullptr ? TerrainEditBlock::NoOwner : TerrainEditBlock::NoTerrain)));
    }

    return true;
}

bool TerrainPaintLayerEditing::End(bool changed) noexcept {
    calls_.end.Execute();
    return changed;
}

bool TerrainPaintLayerEditing::Run(StringView title,
                                   const TerrainToolTransaction::Edit& edit) noexcept {
    TerrainToolTransaction transaction(target_, title);
    if (auto done = transaction.Run(edit); !done) {
        transaction.Cancel();
        return Fail(title, done.Error(), TerrainLayerFailedText());
    }

    transaction.Close();
    return true;
}

bool TerrainPaintLayerEditing::RunAssign(StringView title, Name layer,
                                         const AssetId& layerInfo) noexcept {
    auto refusal = CheckTerrainTargetLayerInfo(target_.GetWorld(), Owner(), layer, layerInfo);
    if (!refusal) {
        return Fail(title, refusal.Error(), TerrainLayerFailedText());
    }

    if (refusal.Value() != TerrainTargetLayerRefusal::None) {
        return Refuse(TerrainTargetLayerRefusalText(refusal.Value()));
    }

    bool changed = false;
    const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        auto assigned =
            SetTerrainTargetLayerInfo(target_.GetWorld(), Owner(), layer, layerInfo, sink);
        changed = assigned && assigned.Value();
        return LayerDone(assigned);
    };
    return Run(title, TerrainToolTransaction::Edit::CreateLambda(edit)) && changed;
}

AssetId TerrainPaintLayerEditing::RunCreateInfo(Name layer, StringView path) noexcept {
    String name(TerrainAllocator());
    String folder(TerrainAllocator());
    Result<void> ready = assets_ != nullptr && assets_->IsOpen()
                             ? CheckNoInfo(layer)
                             : Result<void>::Failure(ErrorCode::NotReady);
    if (ready) {
        ready = ReadName(layer, name);
    }

    if (ready && path.IsEmpty()) {
        ready = ReadFolder(folder);
    }

    const auto create = [&]() noexcept {
        const TerrainLayerInfoAssets assets(*assets_, preferences_.ProjectSettings());
        return path.IsEmpty() ? assets.Create(name.View(), folder.View())
                              : assets.CreateAt(name.View(), path);
    };
    auto created = ready ? create() : Result<AssetId>::Failure(ready.Error());
    if (!created) {
        (void)End(Fail(LayerCreateInfoTitle, created.Error(), TerrainLayerInfoFailedText()));
        return {};
    }

    const bool assigned = RunAssign(LayerCreateInfoTitle, layer, created.Value());
    return End(assigned) ? created.Value() : AssetId{};
}

bool TerrainPaintLayerEditing::RunClear(TerrainEditLayerClearTargets targets) noexcept {
    if (const TerrainEditBlock block = TerrainLayerBlock(target_);
        block != TerrainEditBlock::None) {
        return Refuse(TerrainEditBlockText(block));
    }

    StringBuilder<LayerTitleBytes> title(TerrainAllocator());
    AppendClearTitle(title);
    bool changed = false;
    const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        auto cleared =
            ClearTerrainEditLayer(target_.GetWorld(), Owner(), target_.EditLayer(), targets, sink);
        changed = cleared && cleared.Value();
        return LayerDone(cleared);
    };
    return Run(title.View(), TerrainToolTransaction::Edit::CreateLambda(edit)) && changed;
}

void TerrainPaintLayerEditing::AppendClearTitle(StringBuilderBase& out) const noexcept {
    // 고른 edit layer의 이름을 undo 메뉴에 보인다. 읽지 못하면 이름 없이 보인다.
    String layerName(TerrainAllocator());
    auto name = target_.GetWorld().With<TerrainEditLayer>(
        target_.EditLayerObject(), [](TerrainEditLayer& value) noexcept { return value.name; });
    if (name) {
        (void)ReadName(name.Value(), layerName);
    }

    out.AppendFormat("Clear Edit Layer {} Data", layerName.View());
}

bool TerrainPaintLayerEditing::RunOrdering(StringView title,
                                           const TerrainTargetLayerOrdering& ordering) noexcept {
    bool changed = false;
    const auto edit = [&](TerrainChangeSink&) noexcept -> Result<void> {
        auto done = SetTerrainTargetLayerOrdering(target_.GetWorld(), Owner(), ordering);
        changed = done && done.Value();
        return LayerDone(done);
    };
    return Run(title, TerrainToolTransaction::Edit::CreateLambda(edit)) && changed;
}

bool TerrainPaintLayerEditing::RunWeights(StringView title, Name layer, bool isFill) noexcept {
    const TerrainInfoLayer* found = Find(layer);
    if (found == nullptr) {
        return Fail(title, ErrorCode::NotFound, TerrainLayerFailedText());
    }

    const TerrainEditBlock block = isFill ? FillBlock(layer) : ClearBlock(layer);
    if (block != TerrainEditBlock::None) {
        return Refuse(TerrainEditBlockText(block));
    }

    const AssetId layerInfo = found->layerInfo;
    bool changed = false;
    const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        World& world = target_.GetWorld();
        const Guid editLayer = target_.EditLayer();
        auto written =
            isFill ? FillTerrainEditLayerPaintLayer(world, Owner(), editLayer, layerInfo, sink)
                   : ClearTerrainEditLayerPaintLayer(world, Owner(), editLayer, layerInfo, sink);
        changed = written && written.Value();
        return LayerDone(written);
    };
    return Run(title, TerrainToolTransaction::Edit::CreateLambda(edit)) && changed;
}

bool TerrainPaintLayerEditing::Refuse(Text&& message) noexcept {
    notice_ = TerrainEditNotice{.kind = ui::NoticeKind::Warning, .message = Move(message)};
    return false;
}

bool TerrainPaintLayerEditing::Fail(StringView what, ErrorCode error, Text&& message) noexcept {
    Log::Error(LogTerrainEditor, "\"{Title}\" failed and changed nothing: {Error}", what,
               ErrorCodeName(error));
    notice_ = TerrainEditNotice{.kind = ui::NoticeKind::Error, .message = Move(message)};
    return false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
