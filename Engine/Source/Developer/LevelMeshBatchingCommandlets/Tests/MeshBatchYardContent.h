#pragma once

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Core/Math/Rotator.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabPlacement.h>
#include <PrefabEditor/EditorLevelWorld.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <World/Actor.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::mesh_batch_yard {

using namespace rocks::commandlet_host;

inline constexpr ContextId YardWorldContext{0x4d42594152440000ull, 1};

// 에셋과 Actor의 고정 id다. 저장소의 Sandbox TestContent가 쓰므로 바꾸지 않는다.
inline constexpr uint64 YardIdHigh = 0x4d42594152440001ull;
inline constexpr AssetId YardLevelId{Guid{YardIdHigh, 1}};
inline constexpr AssetId YardBatchedLevelId{Guid{YardIdHigh, 2}};
inline constexpr AssetId YardPrefabId{Guid{YardIdHigh, 3}};
inline constexpr Guid YardPlacement{YardIdHigh, 4};
inline constexpr uint64 YardFirstActor = 0x100;

inline constexpr StringView YardLevelPath = "/Game/Maps/MeshBatchYard";
inline constexpr StringView YardBatchedLevelPath = "/Game/Maps/MeshBatchYardBatched";
inline constexpr StringView YardPrefabPath = "/Game/Prefabs/P_MeshBatchYard";

// 상자의 줄과 칸, 인스턴스 컴포넌트의 인스턴스 수다.
inline constexpr int32 YardRows = 4;
inline constexpr int32 YardColumns = 6;
inline constexpr int32 YardInstancedBlocks = 5;
// 바닥과 뒷벽, 상자들, 숨긴 상자, 거리 밖 상자, 인스턴스 컴포넌트다.
inline constexpr int32 YardComponents = 2 + YardRows * YardColumns + 2 + 1;
inline constexpr int32 YardInstances = YardComponents - 1 + YardInstancedBlocks;
// 머티리얼 셋과, 값이 달라 따로 묶이는 숨긴 상자, 거리 밖 상자, 인스턴스 컴포넌트다.
inline constexpr int32 YardBatches = 6;

// 원본이 쓰는 에셋이다. 메시는 한 변이 1 cm이고 원점이 가운데인 정육면체다.
struct YardAssets {
    AssetId cube;
    AssetId white;
    AssetId red;
    AssetId green;
};

// 묶기 화면 확인의 두 레벨을 열린 프로젝트에 저장한다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md
// 16.43.10절). 이미 있으면 실패한다. prefab은 SaveOriginal이 비워 두고, 둘 사이에 묶기 명령이
// 채운다.
//
// 예:
//   REQUIRE(MeshBatchYardContent(allocator, session, assets).SaveOriginal());
//   ... level-mesh-batch --level=/Game/Maps/MeshBatchYard --prefab=/Game/Prefabs/P_MeshBatchYard
//   ... REQUIRE(MeshBatchYardContent(allocator, session, assets).SaveBatched());
class MeshBatchYardContent {
public:
    MeshBatchYardContent(Allocator& allocator, EditSession& session,
                         const YardAssets& assets) noexcept
        : allocator_(allocator), session_(session), assets_(assets) {
    }

    // 원본 레벨과 빈 prefab을 저장한다.
    Result<void> SaveOriginal() noexcept {
        auto logical = ParseLogicalPath(allocator_, YardPrefabPath);
        if (!logical) {
            return Result<void>::Failure(logical.Error());
        }

        auto created =
            Packages().Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), YardPrefabId);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        auto saved = Packages().Save(YardPrefabId, session_.lock, EditorSaveOptions{});
        if (!saved) {
            return Result<void>::Failure(saved.Error());
        }

        return SaveLevelWith(YardLevelId, YardLevelPath,
                             [&](EditorLevelWorld& world, ObjectHandle level) noexcept {
                                 return SpawnMeshes(world.Get(), level);
                             });
    }

    // prefab을 놓은 레벨을 저장한다.
    Result<void> SaveBatched() noexcept {
        return SaveLevelWith(
            YardBatchedLevelId, YardBatchedLevelPath,
            [&](EditorLevelWorld& world, ObjectHandle level) noexcept -> Result<void> {
                PrefabPlacement placement(allocator_);
                placement.instanceGuid = YardPlacement;
                if (auto assigned = placement.prefab.TryAssign(YardPrefabId, StringView());
                    !assigned) {
                    return assigned;
                }

                const PrefabPlacementArchetypes& archetypes = world.Placements().Archetypes();
                auto source = archetypes.resolve(YardPrefabId, nullptr, archetypes.user);
                if (!source) {
                    return Result<void>::Failure(source.Error());
                }

                placement.baseRevision = source.Value().archetype->ResolvedRevision();
                auto placed = SpawnPrefabPlacement(world.Placements(), level, placement);
                return placed ? Result<void>::Success() : Result<void>::Failure(placed.Error());
            });
    }

private:
    // 상자 하나의 자리, 크기(cm), yaw(도)다.
    struct Block {
        Vec3d center;
        Vec3d size;
        double yaw = 0.0;
        AssetId material;
    };

    // PlayerStart의 자리와 pitch다. 90도 시야에 마당 전체가 들어온다.
    static constexpr Vec3d StartLocation{-700.0, 0.0, 330.0};
    static constexpr double StartPitch = -20.0;
    // 카메라 쪽 면이 밝도록 카메라 뒤에서 비춘다.
    static constexpr double SunPitch = -46.0;
    static constexpr double SunYaw = 30.0;
    // 거리 밖 상자의 최대 그리기 거리다. 카메라에서 상자까지는 그 두 배가 넘는다.
    static constexpr float CulledDrawDistance = 300.0f;

    EditorPackageSet& Packages() noexcept {
        return session_.service->Packages();
    }

    Guid NextActor() noexcept {
        return Guid{YardIdHigh, YardFirstActor + actorCount_++};
    }

    static Transform PlaceOf(const Block& block) noexcept {
        return Transform(Rotator<double>(0.0, block.yaw, 0.0).ToQuaternion(), block.center,
                         block.size);
    }

    // 레벨을 만들어 광원과 PlayerStart를 놓고 fill(EditorLevelWorld&, 레벨)을 부른 뒤 저장한다.
    template <class Fill>
    Result<void> SaveLevelWith(AssetId id, StringView path, Fill&& fill) noexcept {
        auto logical = ParseLogicalPath(allocator_, path);
        if (!logical) {
            return Result<void>::Failure(logical.Error());
        }

        auto made =
            NewLevelAsset(allocator_, Packages(), session_.types.Types(), logical.Value(), id);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        EditorLevelWorldDesc desc;
        desc.packages = &Packages();
        desc.types = &session_.types.Types();
        desc.names = &session_.types.Names();
        desc.name = "MeshBatchYardContent";
        desc.context = YardWorldContext;
        EditorLevelWorld world(allocator_);
        if (auto opened = world.Open(desc); !opened) {
            return opened;
        }

        // 저장이 놓은 prefab을 레벨의 배치 기록에 담게 한다. 없으면 배치가 저장되지 않는다.
        auto sync = PrefabPlacementSync::Create(allocator_, world.Placements());
        if (!sync) {
            return Result<void>::Failure(sync.Error());
        }

        auto level = world.OpenLevel(id, true, nullptr);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        const ObjectHandle target = level.Value().level;
        actorCount_ = 0;
        if (auto lit = SpawnView(world.Get(), target); !lit) {
            return lit;
        }

        if (auto filled = fill(world, target); !filled) {
            return filled;
        }

        if (auto settled = world.Get().Settle(); !settled) {
            return settled;
        }

        auto saved =
            SaveLevel(allocator_, Packages(), session_.lock, world.Get(), target, id, nullptr);
        return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
    }

    // 두 레벨이 똑같이 갖는 광원과 PlayerStart다.
    Result<void> SpawnView(World& world, ObjectHandle level) noexcept {
        SpawnParams sun = SpawnParams::At(Transform{}, level);
        sun.entityGuid = NextActor();
        auto light = world.SpawnActor<DirectionalLight>(sun);
        if (!light) {
            return Result<void>::Failure(light.Error());
        }

        auto component =
            world.With<DirectionalLight>(light.Value(), [](DirectionalLight& value) noexcept {
                return value.LightComponentHandle();
            });
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        // 생성 변환의 회전은 root 기본 회전에 곱해지므로 root에 직접 준다.
        auto turned = world.With<SceneComponent>(
            component.Value(), [](SceneComponent& value) noexcept -> Result<void> {
                value.SetMobility(ComponentMobility::Movable);
                return value.SetRelativeRotation(
                    Rotator<double>(SunPitch, SunYaw, 0.0).ToQuaternion());
            });
        if (!turned) {
            return turned;
        }

        SpawnParams start =
            SpawnParams::At(Transform(Rotator<double>(StartPitch, 0.0, 0.0).ToQuaternion(),
                                      StartLocation, Vec3d::One()),
                            level);
        start.entityGuid = NextActor();
        auto spawned = world.SpawnActor<PlayerStart>(start);
        return spawned ? Result<void>::Success() : Result<void>::Failure(spawned.Error());
    }

    Result<void> SpawnMeshes(World& world, ObjectHandle level) noexcept {
        const Block shell[] = {
            {Vec3d(0.0, 0.0, -10.0), Vec3d(1200.0, 1400.0, 20.0), 0.0, assets_.white},
            {Vec3d(450.0, 0.0, 250.0), Vec3d(20.0, 1400.0, 500.0), 0.0, assets_.white}};
        for (const Block& block : shell) {
            if (auto spawned = SpawnBlock(world, level, block); !spawned) {
                return Result<void>::Failure(spawned.Error());
            }
        }

        if (auto spawned = SpawnGrid(world, level); !spawned) {
            return spawned;
        }

        if (auto spawned = SpawnUnseen(world, level); !spawned) {
            return spawned;
        }

        return SpawnInstanced(world, level);
    }

    // 상자 격자다. 자리마다 회전과 높이가 다르고 다섯 번째마다 거울상이다.
    Result<void> SpawnGrid(World& world, ObjectHandle level) noexcept {
        const AssetId materials[] = {assets_.red, assets_.green, assets_.white};
        for (int32 index = 0; index < YardRows * YardColumns; ++index) {
            const int32 row = index / YardColumns;
            const int32 column = index % YardColumns;
            const double height = 60.0 + 20.0 * ((row + column) % 4);
            Block block;
            block.center = Vec3d(-200.0 + 150.0 * row, -375.0 + 150.0 * column, height * 0.5);
            block.size = Vec3d(80.0, index % 5 == 4 ? -80.0 : 80.0, height);
            block.yaw = 15.0 * index;
            block.material = materials[index % 3];
            if (auto spawned = SpawnBlock(world, level, block); !spawned) {
                return Result<void>::Failure(spawned.Error());
            }
        }

        return Result<void>::Success();
    }

    // 화면에 나오지 않아야 하는 상자 둘이다: 숨긴 Actor와, 카메라가 최대 그리기 거리 밖에 있는 것.
    Result<void> SpawnUnseen(World& world, ObjectHandle level) noexcept {
        const Block hidden{Vec3d(-250.0, -150.0, 220.0), Vec3d(120.0, 120.0, 120.0), 0.0,
                           assets_.red};
        auto spawned = SpawnBlock(world, level, hidden);
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        auto hid = world.With<Actor>(spawned.Value(), [](Actor& value) noexcept {
            return value.SetActorHiddenInGame(true);
        });
        if (!hid) {
            return hid;
        }

        const Block culled{Vec3d(0.0, 150.0, 220.0), Vec3d(120.0, 120.0, 120.0), 0.0,
                           assets_.green};
        spawned = SpawnBlock(world, level, culled);
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        auto mesh = MeshOf(world, spawned.Value());
        if (!mesh) {
            return Result<void>::Failure(mesh.Error());
        }

        return world.With<StaticMeshComponent>(
            mesh.Value(), [](StaticMeshComponent& value) noexcept {
                return value.SetDesiredMaxDrawDistance(CulledDrawDistance);
            });
    }

    // 뒷벽 앞에 한 줄로 선 인스턴스 컴포넌트 하나다.
    Result<void> SpawnInstanced(World& world, ObjectHandle level) noexcept {
        SpawnParams params = SpawnParams::At(Transform{}, level);
        params.entityGuid = NextActor();
        auto actor = world.SpawnActor<Actor>(params);
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto component = world.AddComponent<InstancedStaticMeshComponent>(actor.Value());
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        auto rooted = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(component.Value());
        });
        if (!rooted) {
            return rooted;
        }

        Transform places[YardInstancedBlocks];
        for (int32 index = 0; index < YardInstancedBlocks; ++index) {
            Block block;
            block.center = Vec3d(390.0, -400.0 + 200.0 * index, 180.0 + 30.0 * index);
            block.size = Vec3d(60.0, 60.0, 60.0);
            block.yaw = 20.0 * index;
            places[index] = PlaceOf(block);
        }

        return world.With<InstancedStaticMeshComponent>(
            component.Value(), [&](InstancedStaticMeshComponent& value) noexcept -> Result<void> {
                value.SetMobility(ComponentMobility::Static);
                if (auto set = SetAssets(value, assets_.green); !set) {
                    return set;
                }

                return value.AddInstances(places);
            });
    }

    Result<ObjectHandle> SpawnBlock(World& world, ObjectHandle level, const Block& block) noexcept {
        SpawnParams params = SpawnParams::At(PlaceOf(block), level);
        params.entityGuid = NextActor();
        auto actor = world.SpawnActor<StaticMeshActor>(params);
        if (!actor) {
            return actor;
        }

        auto mesh = MeshOf(world, actor.Value());
        if (!mesh) {
            return mesh;
        }

        auto set =
            world.With<StaticMeshComponent>(mesh.Value(), [&](StaticMeshComponent& value) noexcept {
                return SetAssets(value, block.material);
            });
        if (!set) {
            return Result<ObjectHandle>::Failure(set.Error());
        }

        return actor;
    }

    static Result<ObjectHandle> MeshOf(World& world, ObjectHandle actor) noexcept {
        return world.With<StaticMeshActor>(actor, [](StaticMeshActor& value) noexcept {
            return value.StaticMeshComponentHandle();
        });
    }

    Result<void> SetAssets(StaticMeshComponent& component, AssetId material) noexcept {
        SoftObjectRef<StaticMesh> mesh(allocator_);
        SoftObjectRef<MaterialBase> surface(allocator_);
        if (auto assigned = mesh.TryAssign(assets_.cube, StringView()); !assigned) {
            return assigned;
        }

        if (auto assigned = surface.TryAssign(material, StringView()); !assigned) {
            return assigned;
        }

        if (auto set = component.SetStaticMesh(mesh); !set) {
            return set;
        }

        return component.SetMaterial(0, surface);
    }

    Allocator& allocator_;
    EditSession& session_;
    YardAssets assets_;
    uint64 actorCount_ = 0;
};

} // namespace rocks::mesh_batch_yard
