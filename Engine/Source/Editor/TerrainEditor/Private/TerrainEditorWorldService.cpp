#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "Grass/TerrainGrassProgress.h"
#include "TerrainEditorAssetOpen.h"
#include "TerrainEditorLog.h"
#include "TerrainPolyteSaving.h"
#include "TerrainSceneBrushRenderer.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorWorldService.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/Grass/TerrainGrassBuilder.h>
#include <TerrainEditor/TerrainBrushScripts.h>
#include <TerrainEditor/TerrainEditorHoleCheck.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorSplineMeshUpdate.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainMaterial/TerrainMaterialLayers.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>

namespace rocks {

TerrainEditorWorldService::TerrainEditorWorldService(editor::EditorWorldServices& services) noexcept
    : services_(services), paintLayers_(services), collision_(services), holeMaterials_(services),
      layerColors_(services), layerHardness_(services), brushImages_(services),
      splineModulation_(services), patchImages_(services), splineMeshes_(services),
      holeMasks_(services), grassMaterials_(services), grassTypes_(services),
      entries_(TerrainAllocator()) {
}

TerrainEditorWorldService::~TerrainEditorWorldService() {
    if (!entries_.IsEmpty()) {
        platform::Fatal("A terrain merge world service was destroyed with attached merge "
                        "processors; release its registration token first");
    }
}

Result<editor::EditorWorldServiceToken>
TerrainEditorWorldService::Register(ModuleLease lease) noexcept {
    if (fileFormats_.HeightFormats().IsEmpty()) {
        if (auto added = fileFormats_.AddDefaults(); !added) {
            return Result<editor::EditorWorldServiceToken>::Failure(added.Error());
        }
    }

    return services_.Add({.name = ServiceName,
                          .started = &TerrainEditorWorldService::Started,
                          .ended = &TerrainEditorWorldService::Ended,
                          .saving = &TerrainEditorWorldService::Saving,
                          .packagesChanged = &TerrainEditorWorldService::PackagesChanged,
                          .tick = &TerrainEditorWorldService::Ticked,
                          .suspended = &TerrainEditorWorldService::Suspended,
                          .context = this,
                          .lease = Move(lease)});
}

TerrainEditorWorldService::OpenWorld
TerrainEditorWorldService::FindOpenWorld(const ObjectRegistry& registry) const noexcept {
    for (const Entry& entry : entries_) {
        if (&entry.world->Objects() == &registry) {
            return {.world = entry.world, .history = entry.history};
        }
    }

    return {};
}

TerrainEditorMerge* TerrainEditorWorldService::Find(const World& world) noexcept {
    const usize index = IndexOf(world);
    return index < entries_.Size() ? entries_[index].merge.Get() : nullptr;
}

TerrainEditorSplineMeshUpdate*
TerrainEditorWorldService::FindSplineMeshUpdate(const World& world) noexcept {
    const usize index = IndexOf(world);
    return index < entries_.Size() ? entries_[index].splineMeshes.Get() : nullptr;
}

TerrainEditorHoleCheck* TerrainEditorWorldService::FindHoleCheck(const World& world) noexcept {
    const usize index = IndexOf(world);
    return index < entries_.Size() ? entries_[index].holes.Get() : nullptr;
}

TerrainWorldDisplay* TerrainEditorWorldService::FindDisplay(const World& world) noexcept {
    const usize index = IndexOf(world);
    return index < entries_.Size() ? entries_[index].display.Get() : nullptr;
}

TerrainGrassBuilder* TerrainEditorWorldService::FindGrassBuilder(const World& world) noexcept {
    const usize index = IndexOf(world);
    return index < entries_.Size() ? entries_[index].grass.Get() : nullptr;
}

TerrainGrassBuildSummary TerrainEditorWorldService::BuildGrassMaps(World& world) noexcept {
    const usize index = IndexOf(world);
    if (index == entries_.Size()) {
        return {};
    }

    const Entry& entry = entries_[index];
    entry.merge->ProcessBeforeSave();
    entry.splineMeshes->ProcessBeforeSave(true);
    TerrainGrassBuildSummary summary = entry.grass->Finish();
    (void)entry.grass->TakeCollisionRequested();
    entry.merge->ProcessCollisionBeforeSave();
    summary.unsaved = static_cast<uint32>(entry.grass->MarkUnsaved());
    entry.grassProgress->Update(entry.grass->PendingCount());
    return summary;
}

void TerrainEditorWorldService::SetGrassRenderer(TerrainGrassMapRenderer* renderer) noexcept {
    grassRenderer_ = renderer;
    for (Entry& entry : entries_) {
        entry.grass->SetRenderer(renderer);
    }
}

Result<void> TerrainEditorWorldService::CollectMaterialLayers(const AssetId& material,
                                                              NamePool& names,
                                                              Array<Name>& out) noexcept {
    out.Clear();
    auto opened = TerrainEditorOpenAsset(services_, material);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto collected = CollectTerrainMaterialLayers(*opened.Value().set,
                                                  opened.Value().representative, names, out);
    return collected ? Result<void>::Success()
                     : Result<void>::Failure(TerrainEditorAssetClassError(collected.Error()));
}

usize TerrainEditorWorldService::IndexOf(const World& world) const noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].world == &world) {
            return index;
        }
    }

    return entries_.Size();
}

Result<void> TerrainEditorWorldService::Started(void* context, World& world,
                                                editor::TransactionHistory& history) noexcept {
    auto& self = *static_cast<TerrainEditorWorldService*>(context);
    if (self.IndexOf(world) < self.entries_.Size()) {
        Log::Error(LogTerrainEditor,
                   "The terrain merge service already has a merge processor for this world; it "
                   "was registered twice");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 자리를 먼저 잡아 테이블에 넣기가 실패하지 않게 한다.
    if (auto reserved = self.entries_.TryReserve(self.entries_.Size() + 1); !reserved) {
        Log::Error(LogTerrainEditor, "The terrain merge processor could not be kept: {Error}",
                   ErrorCodeName(reserved.Error()));
        return reserved;
    }

    auto made = UniquePtr<TerrainEditorMerge>::TryMake(TerrainAllocator(), world, history,
                                                       self.paintLayers_, self.collision_,
                                                       self.splineModulation_, self.splineMeshes_);
    if (!made) {
        Log::Error(LogTerrainEditor, "The terrain merge processor could not be made: {Error}",
                   ErrorCodeName(made.Error()));
        return Result<void>::Failure(made.Error());
    }

    auto brushRenderer = UniquePtr<TerrainSceneBrushRenderer>::TryMake(TerrainAllocator(), world);
    if (!brushRenderer) {
        Log::Error(LogTerrainEditor,
                   "The renderer of the terrain script brushes could not be made: {Error}",
                   ErrorCodeName(brushRenderer.Error()));
        return Result<void>::Failure(brushRenderer.Error());
    }

    auto brushScripts = UniquePtr<TerrainBrushScripts>::TryMake(TerrainAllocator(), world);
    if (!brushScripts) {
        Log::Error(LogTerrainEditor,
                   "The code reader of the terrain script brushes could not be made: {Error}",
                   ErrorCodeName(brushScripts.Error()));
        return Result<void>::Failure(brushScripts.Error());
    }

    auto boxes = UniquePtr<TerrainSplineWorldMeshBoxes>::TryMake(TerrainAllocator(), world);
    auto meshes = boxes ? UniquePtr<TerrainEditorSplineMeshUpdate>::TryMake(
                              TerrainAllocator(), world, history, *boxes.Value())
                        : Result<UniquePtr<TerrainEditorSplineMeshUpdate>>::Failure(boxes.Error());
    if (!meshes) {
        Log::Error(LogTerrainEditor,
                   "The update of the terrain spline meshes could not be made: {Error}",
                   ErrorCodeName(meshes.Error()));
        return Result<void>::Failure(meshes.Error());
    }

    auto holes = UniquePtr<TerrainEditorHoleCheck>::TryMake(TerrainAllocator(), world, history,
                                                            self.holeMaterials_);
    if (!holes) {
        Log::Error(LogTerrainEditor, "The terrain hole check could not be made: {Error}",
                   ErrorCodeName(holes.Error()));
        return Result<void>::Failure(holes.Error());
    }

    auto display =
        UniquePtr<TerrainWorldDisplay>::TryMake(TerrainAllocator(), world, self.layerColors_);
    if (!display) {
        Log::Error(LogTerrainEditor, "The terrain editor display could not be made: {Error}",
                   ErrorCodeName(display.Error()));
        return Result<void>::Failure(display.Error());
    }

    auto grass = UniquePtr<TerrainGrassBuilder>::TryMake(TerrainAllocator(), world, history,
                                                         self.grassMaterials_);
    if (!grass) {
        Log::Error(LogTerrainEditor, "The terrain grass map builder could not be made: {Error}",
                   ErrorCodeName(grass.Error()));
        return Result<void>::Failure(grass.Error());
    }

    auto progress = UniquePtr<TerrainGrassProgress>::TryMake(TerrainAllocator());
    if (!progress) {
        Log::Error(LogTerrainEditor, "The terrain grass progress could not be made: {Error}",
                   ErrorCodeName(progress.Error()));
        return Result<void>::Failure(progress.Error());
    }

    grass.Value()->SetRenderer(self.grassRenderer_);
    made.Value()->Brushes().SetRenderer(brushRenderer.Value().Get());
    made.Value()->Brushes().SetCodeSource(brushScripts.Value().Get());
    Entry entry;
    entry.world = &world;
    entry.history = &history;
    entry.brushRenderer = Move(brushRenderer.Value());
    entry.brushScripts = Move(brushScripts.Value());
    entry.merge = Move(made.Value());
    entry.splineMeshBoxes = Move(boxes.Value());
    entry.splineMeshes = Move(meshes.Value());
    entry.holes = Move(holes.Value());
    entry.display = Move(display.Value());
    entry.grass = Move(grass.Value());
    entry.grassProgress = Move(progress.Value());
    entry.grassRebuilds = terrain::ConsoleGrassMapRebuildSerial();
    if (auto pushed = self.entries_.TryPushBack(Move(entry)); !pushed) {
        platform::Fatal("A reserved terrain merge processor entry could not be added");
    }

    // Attach가 실패 원인을 Error로 남긴다. 테이블에서 빼고 그 오류를 돌려준다 — 병합 없이 여는
    // 대체는 하지 않는다(그 레벨 열기가 실패한다).
    // 빼면서 부서지는 처리기가 스스로 뗀다.
    Entry& added = self.entries_[self.entries_.Size() - 1];
    // Attach와 아래 검사가 패치를 읽는다.
    self.UsePatchImages(world, true);
    auto attached = added.merge->Attach();
    if (attached) {
        attached = added.holes->Attach();
    }

    if (!attached) {
        if (auto removed = self.entries_.TryPopBack(); !removed) {
            platform::Fatal("A terrain merge processor entry could not be removed");
        }

        self.UsePatchImages(world, false);

        return attached;
    }

    // 열기 검사(2.3절 TN2e)와 재저장 목록(5.7절 TN2d5 — 레벨 적재 때 등록 맞추기가 바꾼 region은
    // 열자마자 수정됨이다)을 기록 없는 구간 하나로 묶어 통지를 한 번으로 모은다.
    TerrainEditorMerge& merge = *self.entries_[self.entries_.Size() - 1].merge;
    auto scope = history.BeginUnrecorded();
    if (scope) {
        merge.CheckOpenedTerrains();
    } else {
        Log::Warning(LogTerrainEditor,
                     "Terrains were not checked at level open: an unrecorded edit scope could not "
                     "be opened: {Error}",
                     ErrorCodeName(scope.Error()));
    }

    merge.MarkModifiedProxies();
    merge.PatchBindings().ReportProblems();
    merge.BrushBindings().ReportProblems();
    if (auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->Grass().SetTypeSource(&self.grassTypes_);
    }

    // 닫힌 동안 바뀐 layer info와 텍스처, 실패한 채 저장한 갱신을 첫 Tick이 따라잡는다(8.12.3절).
    RequestSplineUpdates(world);
    merge.ReserveSplineMeshesChanged({});
    return Result<void>::Success();
}

void TerrainEditorWorldService::RequestSplineUpdates(World& world) noexcept {
    if (auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->RequestAllSplineUpdates();
    }
}

void TerrainEditorWorldService::UsePatchImages(World& world, bool isUsed) noexcept {
    if (auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->SetPatchImages(isUsed ? &patchImages_ : nullptr);
    }
}

void TerrainEditorWorldService::Ended(void* context, World& world) noexcept {
    auto& self = *static_cast<TerrainEditorWorldService*>(context);
    const usize index = self.IndexOf(world);
    if (index == self.entries_.Size()) {
        return;
    }

    self.brushImages_.Clear();
    self.splineModulation_.Clear();
    self.holeMasks_.Clear();
    self.grassMaterials_.Clear();
    if (auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->Grass().SetTypeSource(nullptr);
    }

    // 빼면서 부서지는 표시와 grass map 만들기가 스스로 걷는다.
    self.entries_[index].holes->Detach();
    self.entries_[index].merge->Detach();
    self.entries_[index].merge->Brushes().SetRenderer(nullptr);
    self.entries_[index].merge->Brushes().SetCodeSource(nullptr);
    if (auto removed = self.entries_.TryRemoveAtSwap(index); !removed) {
        platform::Fatal("A terrain merge processor entry could not be removed");
    }

    self.UsePatchImages(world, false);
    self.patchImages_.Clear();
}

void TerrainEditorWorldService::Saving(void* context, World& world, AssetId level,
                                       bool copy) noexcept {
    // 저장할 레벨과 상관없이 남은 예약을 모두 처리한다(5.7절 TN2d5).
    auto& self = *static_cast<TerrainEditorWorldService*>(context);
    if (TerrainEditorMerge* merge = self.Find(world)) {
        merge->ProcessBeforeSave();
        self.ReportMissingPatchLevels(*merge);
    }

    // 자동 저장의 사본은 메시를 다 읽기를 기다리지 않는다.
    if (TerrainEditorSplineMeshUpdate* meshes = self.FindSplineMeshUpdate(world)) {
        meshes->ProcessBeforeSave(!copy);
    }

    // 자동 저장은 사용자를 멈추지 않는다: 낡은 map은 그대로 저장되고 다시 열면 이어서 만든다.
    if (TerrainGrassBuilder* grass = copy ? nullptr : self.FindGrassBuilder(world)) {
        grass->ProcessBeforeSave();
        (void)grass->TakeCollisionRequested();
    }

    // 방금 만든 map과 앞의 처리에서 남은 것이 충돌에 들어간 채 저장한다.
    if (TerrainEditorMerge* merge = self.Find(world)) {
        merge->ProcessCollisionBeforeSave();
    }

    // 자동 저장의 사본은 묶음을 고치지 않는다: 사본의 높이로 만들 메시는 저장된 레벨에 없다.
    if (!copy) {
        (void)SaveTerrainPolyteGroups(world, level);
    }
}

void TerrainEditorWorldService::ReportMissingPatchLevels(TerrainEditorMerge& merge) noexcept {
    const EditorPackageSet* const packages = services_.AssetPackages();
    const AssetIndex* const index = packages != nullptr ? packages->Index() : nullptr;
    for (const AssetId& level : merge.MissingPatchLevels()) {
        auto entry = index != nullptr
                         ? index->FindById(level)
                         : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
        Log::Warning(LogTerrainEditor,
                     "The terrain was updated without the terrain patches of level {Level} "
                     "'{Path}', which is not loaded; the patches are applied again when that level "
                     "is loaded, and the terrain cannot be cooked until then",
                     level, entry ? entry.Value()->path.View() : StringView());
    }

    merge.ClearMissingPatchLevels();
}

void TerrainEditorWorldService::PackagesChanged(void* context, World& world,
                                                Span<const AssetId> packages) noexcept {
    auto& self = *static_cast<TerrainEditorWorldService*>(context);
    if (self.splineModulation_.PackagesChanged(packages)) {
        RequestSplineUpdates(world);
    }

    // 다음 Tick이 패치를 다시 견준다.
    self.patchImages_.PackagesChanged();
    if (TerrainEditorMerge* merge = self.Find(world)) {
        merge->ReservePaintLayersChanged(packages);
        merge->ReservePhysicalMaterialsChanged(packages);
        merge->ReserveSplineMeshesChanged(packages);
    }

    if (TerrainEditorSplineMeshUpdate* meshes = self.FindSplineMeshUpdate(world)) {
        meshes->PackagesChanged(packages);
    }

    // 지형 머티리얼의 부모가 바뀌었을 수도 있어 packages로 거르지 않는다.
    if (TerrainEditorHoleCheck* holes = self.FindHoleCheck(world)) {
        holes->ReserveCheck();
    }

    if (auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->Grass().TypesChanged(packages);
    }

    ++self.packagesRevision_;
    self.brushImages_.PackagesChanged(packages);
    self.holeMasks_.PackagesChanged();
    // layer info의 표시 색이 바뀌었을 수도 있다.
    if (TerrainWorldDisplay* display = self.FindDisplay(world)) {
        display->LayerColorsChanged();
    }
}

void TerrainEditorWorldService::Ticked(void* context, World& world) noexcept {
    auto& self = *static_cast<TerrainEditorWorldService*>(context);
    const usize index = self.IndexOf(world);
    if (index == self.entries_.Size()) {
        return;
    }

    if (self.splineModulation_.TakeSettingChange()) {
        RequestSplineUpdates(world);
    }

    Entry& entry = self.entries_[index];
    entry.merge->PatchBindings().RunCommands();
    TickBrushes(entry);
    entry.merge->Tick();
    self.ReportMissingPatchLevels(*entry.merge);
    entry.splineMeshes->Tick();
    if (entry.holes->Tick(entry.merge->RenderProcessCount())) {
        (void)self.onInvisibleHoles_.ExecuteIfBound();
    }

    const TerrainViewMode before = entry.display->ViewMode();
    if (FollowsViewMode(world)) {
        entry.display->SetViewMode(terrain::ConsoleViewMode());
    }

    const bool isViewChanged = entry.display->ViewMode() != before;
    entry.display->Update();
    self.TickGrass(world, entry);
    const bool isBrushChanged = TakeBrushStatus(entry);
    if (isViewChanged) {
        (void)self.onViewModeChanged_.ExecuteIfBound();
    }

    if (isBrushChanged) {
        (void)self.onBrushStatusChanged_.ExecuteIfBound();
    }
}

bool TerrainEditorWorldService::TakeBrushStatus(Entry& entry) noexcept {
    const TerrainEditorBrushes& brushes = entry.merge->Brushes();
    const uint64 status = brushes.StatusSerial();
    const bool isSlow = brushes.IsRunSlow(platform::MonotonicNanoseconds());
    const bool isChanged = status != entry.brushStatus || isSlow != entry.isBrushSlow;
    entry.brushStatus = status;
    entry.isBrushSlow = isSlow;
    return isChanged;
}

void TerrainEditorWorldService::Suspended(void* context, World& world) noexcept {
    auto& self = *static_cast<TerrainEditorWorldService*>(context);
    const usize index = self.IndexOf(world);
    if (index != self.entries_.Size()) {
        self.entries_[index].merge->Brushes().Cancel();
        // 멈춘 동안은 brush에 지난 시간이 아니다.
        self.entries_[index].tickedAt = 0;
        self.entries_[index].grass->Suspend();
        self.entries_[index].grassProgress->Update(0);
    }
}

void TerrainEditorWorldService::TickBrushes(Entry& entry) noexcept {
    TerrainEditorBrushes& brushes = entry.merge->Brushes();
    if (entry.brushScripts->TakeReload()) {
        brushes.NoteReloaded();
    }

    brushes.RunCommands();
    const uint64 now = platform::MonotonicNanoseconds();
    const uint64 passed = entry.tickedAt != 0 ? now - entry.tickedAt : 0;
    entry.tickedAt = now;
    brushes.TickBrushes(static_cast<double>(passed) / 1.0e9);
}

void TerrainEditorWorldService::TickGrass(World& world, Entry& entry) noexcept {
    if (FollowsViewMode(world)) {
        entry.grass->SetMaxRendering(static_cast<uint32>(terrain::ConsoleGrassMapMaxRendering()));
    }

    if (const uint32 rebuilds = terrain::ConsoleGrassMapRebuildSerial();
        rebuilds != entry.grassRebuilds) {
        entry.grassRebuilds = rebuilds;
        entry.grass->RebuildAll();
    }

    entry.grass->Tick();
    if (entry.grass->TakeCollisionRequested()) {
        entry.merge->NoticeRequests();
    }

    entry.grassProgress->Update(entry.grass->PendingCount());
}

bool TerrainEditorWorldService::FollowsViewMode(const World& world) noexcept {
    const RenderTerrainScene* scene = world.GetRenderTerrainScene();
    return scene != nullptr && scene->ConnectionSerial() != 0;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
