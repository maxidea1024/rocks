#pragma once

// 숲 에셋(FoliageSpawner) 하나와 볼륨을 놓는 편집기 장면이다(Docs/Design/Foliage 13.9절, 13.11절
// FL5d). 숲에는 상자 타입 하나가 자란다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Volumes/FoliageVolumeSession.h"
#include "FoliagePalettePanelTestSupport.h"

#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/FoliageSpawner.generated.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <Platform/Thread.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>

namespace rocks::test::foliage_forest_support {

using namespace rocks::test::foliage_palette_panel_support;

inline constexpr StringView ForestPath = "/Game/Foliage/Forest";
inline constexpr float ForestTileSize = 1000.0f;

struct ForestScene : PaletteScene {
    explicit ForestScene(AssetEnv& env) noexcept : PaletteScene(env) {
    }

    ~ForestScene() {
        services.notifications = nullptr;
        notifications.Detach();
    }

    bool Start() noexcept {
        if (!StartAssetEditing() || !PaletteScene::Start() || !StartNotifications()) {
            return false;
        }

        forest = MakeAsset(ForestPath, GeneratedType<FoliageSpawner>::Id());
        return EditAsset<FoliageSpawner>(
                   forest,
                   [](FoliageSpawner& value) noexcept {
                       value.tileSize = ForestTileSize;
                       value.numUniqueTiles = 2;
                       CHECK(value.foliageTypes.TryEmplaceBack(FoliageAllocator()) &&
                             value.foliageTypes[0].TryAssign(FixedId(BushAsset), StringView()));
                   }) &&
               EditAsset<FoliageTypeActor>(FixedId(BushAsset), [](FoliageTypeActor& type) noexcept {
                   // 타일마다 씨앗 64개다. 더 퍼지지 않는다.
                   type.initialSeedDensity = 8.0f;
                   type.seedsPerStep = 0;
                   type.collisionRadius = 5.0f;
                   type.shadeRadius = 5.0f;
                   type.proceduralScale = Interval<float>(1.0f, 1.0f);
               });
    }

    // 에셋을 사용자처럼 되돌리기 하나로 고친다. 저장하지 않는다.
    template <class Class, class Edit>
    bool EditAsset(const AssetId& id, Edit&& edit) noexcept {
        EditorPackageSet& packages = level.base.session.Packages();
        if (!packages.Open(id)) {
            return false;
        }

        const ObjectHandle asset = OpenedAsset(id);
        const auto write = [&]() noexcept -> Result<void> {
            auto writable = packages.Registry().ResolveForWrite<Class>(packages.Access(), asset);
            if (!writable) {
                return Result<void>::Failure(writable.Error());
            }

            auto value = writable.Value().Get();
            if (value) {
                edit(*value.Value());
            }

            return value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        };
        return editor::EditRecorded(assetEditing->History(), packages, "Edit Forest",
                                    Span<const ObjectHandle>(&asset, 1),
                                    editor::RecordedWrite::CreateLambda(write))
            .IsOk();
    }

    // 가운데가 (x, 0, 0)이고 가로 반이 half인 볼륨을 되돌리기 없이 놓는다.
    ObjectHandle AddVolume(double x, double half, bool hasForest = true) noexcept {
        auto scope = Document().History().BeginUnrecorded();
        const Transform place(Quatd::Identity(), Vec3d(x, 0.0, 0.0), Vec3d(half * 0.01, 2.0, 1.0));
        auto volume =
            Current().SpawnActor<FoliageVolume>(SpawnParams::At(place, level.levels->Level()));
        CHECK(scope && volume);
        if (!volume) {
            return {};
        }

        if (hasForest) {
            EditVolume(volume.Value(), [this](FoliageVolume& value) noexcept {
                CHECK(value.spawner.TryAssign(forest, StringView()));
            });
        }

        Frame();
        return volume.Value();
    }

    template <class Edit>
    void EditVolume(ObjectHandle volume, Edit&& edit) noexcept {
        CHECK(Current().With<FoliageVolume>(volume, edit));
    }

    FoliageVolumeSession& Forest() noexcept {
        return *service.Volumes();
    }

    // 도는 일이 끝날 때까지 프레임을 돌린다.
    bool Finish() noexcept {
        constexpr int32 MaxFrames = 20000;
        for (int32 frame = 0; frame < MaxFrames && Forest().IsRunning(); ++frame) {
            Frame();
            platform::YieldThread();
        }

        return !Forest().IsRunning();
    }

    bool Grow(Span<const ObjectHandle> volumes) noexcept {
        Forest().Respawn(volumes);
        return Finish();
    }

    bool Grow(ObjectHandle volume) noexcept {
        return Grow(Span<const ObjectHandle>(&volume, 1));
    }

    FoliageVolumeBlock RespawnBlock(ObjectHandle actor) noexcept {
        return Forest().RespawnBlock(Span<const ObjectHandle>(&actor, 1));
    }

    FoliageVolumeBlock ClearBlock(ObjectHandle actor) noexcept {
        return Forest().ClearBlock(Span<const ObjectHandle>(&actor, 1));
    }

    // entity인 볼륨이 심은 식생의 수다.
    usize CountGrown(const Guid& entity) noexcept {
        Array<ObjectHandle> cells(FoliageAllocator());
        CHECK(Foliage().AppendCells(cells));
        usize count = 0;
        for (const ObjectHandle cell : cells) {
            CHECK(Current().With<FoliageCellComponent>(
                cell, [&](const FoliageCellComponent& value) noexcept {
                    for (const FoliageEditBlock& block : value.Blocks()) {
                        for (const FoliageInstance& plant : block.instances) {
                            count += plant.volume < value.Volumes().Size() &&
                                             value.Volumes()[plant.volume].entity == entity
                                         ? 1
                                         : 0;
                        }
                    }
                }));
        }

        return count;
    }

    usize CountGrown(ObjectHandle volume) noexcept {
        return CountGrown(Current().GetEntityId(volume));
    }

    bool Undo() noexcept {
        auto undone = Document().History().Undo();
        const bool isUndone = undone && undone.Value().structuralFailed == 0;
        Frame();
        return isUndone;
    }

    bool Redo() noexcept {
        auto redone = Document().History().Redo();
        const bool isRedone = redone && redone.Value().structuralFailed == 0;
        Frame();
        return isRedone;
    }

    // 팔레트에서 type 하나만 고른다.
    bool ChooseType(const AssetId& type) noexcept {
        Views().Active().ClearSelection();
        return Choose(type);
    }

    // 떠 있는 알림이다. 여럿이면 첫째, 없으면 null이다.
    ui::NotificationItem* Notice() noexcept {
        return FindPart<ui::NotificationItem>(
            notices.Get(), [](const ui::NotificationItem&) noexcept { return true; });
    }

    AssetId forest;
    SharedPtr<ui::NotificationList> notices;

private:
    bool StartNotifications() noexcept {
        auto made =
            SharedPtr<ui::NotificationList>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!made || !view->Parent()->TryAddChild(made.Value())) {
            return false;
        }

        notices = made.Value();
        app.SetNotificationList(notices);
        notifications.Attach(notices, {});
        services.notifications = &notifications;
        return Show();
    }
};

} // namespace rocks::test::foliage_forest_support
#endif
