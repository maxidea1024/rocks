// 식생 모드의 셸 self-test 가운데 볼륨의 단계다(Docs/Design/Foliage 13.11절 FL5d).
#include "FoliageModeSelfCheck.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Volumes/FoliageVolumeBlock.h"
#include "../Volumes/FoliageVolumeSession.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageSpawner.generated.h>
#include <Foliage/FoliageSpawner.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <Foliage/Volumes/FoliageVolumeBox.generated.h>
#include <Foliage/Volumes/FoliageVolumeBox.h>
#include <Object/NativeClass.h>
#include <Platform/Clock.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView SelfCheckForestPath = "/Game/SelfCheckForest";
// 상자의 반 크기는 100 cm다. 한 변이 100 m와 1 km다.
constexpr Vec3d SelfCheckVolumeScale(50.0, 50.0, 10.0);
constexpr Vec3d SelfCheckWideVolumeScale(500.0, 500.0, 10.0);

} // namespace

AssetId FoliageModeSelfCheck::MakeForest() noexcept {
    const auto fill = [this](const editor::AssetCreateInitArgs& made) noexcept -> Result<void> {
        return editor::WriteObject<FoliageSpawner>(
            made.packages.Registry(), made.packages.Access(), made.object,
            [this](FoliageSpawner& forest) noexcept -> Result<void> {
                SoftObjectRef<FoliageType> type(FoliageAllocator());
                auto kept = type.TryAssign(type_, StringView());
                return kept ? forest.foliageTypes.TryPushBack(Move(type)) : Move(kept);
            });
    };
    editor::AssetOperationReport report(FoliageAllocator());
    const auto made =
        services_.assets->CreateAsset(SelfCheckForestPath, ObjectTypeIdOf<FoliageSpawner>(),
                                      editor::AssetCreateInitializer::CreateLambda(fill), report);
    return Expect(made.IsOk(), "a foliage spawner is created") ? report.id : AssetId{};
}

bool FoliageModeSelfCheck::Plant(ObjectHandle volume, StringView what) noexcept {
    const Span<const ObjectHandle> volumes(&volume, 1);
    const usize undos = UndoCount();
    const usize before = PlantCount();
    if (!Expect(volumes_->RespawnBlock(volumes) == FoliageVolumeBlock::None,
                "the volume can be simulated")) {
        return false;
    }

    const uint64 start = platform::MonotonicTicks();
    volumes_->Respawn(volumes);
    const bool isDone = DrawUntil(
        Delegate<bool()>::CreateLambda([this]() noexcept { return !volumes_->IsRunning(); }));
    const double seconds = static_cast<double>(platform::MonotonicTicks() - start) /
                           static_cast<double>(platform::MonotonicTickFrequency());
    Log::Info(LogFoliageEditor,
              "Foliage self-check: a {What} volume planted {Count} foliage instances in {Ms} ms",
              what, PlantCount() - before, seconds * 1000.0);
    return Expect(isDone && Draw() && PlantCount() > before && UndoCount() == undos + 1,
                  "the volume plants a forest in one undo step");
}

bool FoliageModeSelfCheck::CheckVolume() noexcept {
    const AssetId forest = MakeForest();
    if (forest == AssetId{} || !Expect(volumes_ != nullptr, "the foliage volumes can be edited")) {
        return false;
    }

    const usize painted = PlantCount();
    const SpawnParams params =
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), SelfCheckVolumeScale),
                        world_.PersistentLevel());
    ObjectHandle volume;
    {
        editor::TransactionScope scope(document_.History(), "Place Foliage Volume");
        const auto placed =
            editor::SpawnActorRecorded<FoliageVolume>(document_.History(), world_, params);
        volume = placed ? placed.Value() : ObjectHandle{};
        (void)world_.With<FoliageVolume>(volume, [&forest](FoliageVolume& value) noexcept {
            value.showDebugTiles = true;
            return value.spawner.TryAssign(forest, StringView());
        });
    }

    // 세부 정보의 단추와 타일의 경계가 보인다.
    const bool isShown =
        !volume.IsNull() &&
        document_.Selection()
            .Apply({editor::SelectionMode::Replace, Span<const ObjectHandle>(&volume, 1)})
            .IsOk() &&
        Draw();
    if (!Expect(isShown, "a foliage volume is placed and selected")) {
        return false;
    }

    (void)Capture("FoliageVolume.ppm");
    if (!Plant(volume, "100 m")) {
        return false;
    }

    (void)Capture("FoliageVolumePlanted.ppm");
    ObjectHandle box;
    (void)world_.With<FoliageVolume>(
        volume, [&box](const FoliageVolume& value) noexcept { box = value.BoxHandle(); });
    (void)world_.With<FoliageVolumeBox>(box, [](FoliageVolumeBox& value) noexcept {
        Transform place = value.RelativeTransform();
        place.scale = SelfCheckWideVolumeScale;
        return value.SetRelativeTransform(place);
    });
    if (!Draw() || !Plant(volume, "1 km")) {
        return false;
    }

    const usize planted = PlantCount();
    bool isDeleted = false;
    {
        editor::TransactionScope scope(document_.History(), "Delete Foliage Volume");
        isDeleted = editor::DestroyActorsRecorded(document_.History(), world_,
                                                  Span<const ObjectHandle>(&volume, 1))
                        .IsOk();
    }

    return Expect(isDeleted && Draw() && PlantCount() == painted,
                  "deleting the volume removes its forest and keeps the painted foliage") &&
           Expect(Undo() && PlantCount() == planted && Redo() && PlantCount() == painted,
                  "undo brings the volume back with its forest");
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
