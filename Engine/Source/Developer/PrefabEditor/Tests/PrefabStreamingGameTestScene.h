#pragma once

#include "../../../Runtime/AssetRuntime/Tests/GateStreamedIoTestSupport.h"
#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"
#include "PrefabLevelCookTestRig.h"

#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssets/LevelLoader.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Streaming/StreamingSource.h>
#include <World/Streaming/IStreamingSourceProvider.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldSave/WorldSaveSubsystem.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

// 쿠킹한 스트리밍 레벨과 prefab을 올린 게임 World 시험 장면이다(PrefabStreamingRuntimeTests·
// PrefabLevelEmbedRuntimeTests).
namespace rocks::prefab_streaming_game_test {

using namespace prefab_level_cook_test;

inline constexpr double FrameSeconds = 1.0 / 60.0;
// 에셋 읽기와 셀 준비를 끝까지 돌리는 횟수 상한이다.
inline constexpr uint32 MaxRounds = 32;

class PointSource final : public IStreamingSourceProvider {
public:
    Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override {
        StreamingSource source(out.GetAllocator());
        source.location = location;
        return out.TryPushBack(Move(source));
    }

    ObjectHandle StreamingSourceOwner() const noexcept override {
        return {};
    }

    Vec3d location{};
};

// 쿠킹한 레벨과 prefab을 올린 게임 World다. extraLevels는 함께 쿠킹해 배포할 다른 레벨이다. plays가
// 참이면 맵을 연 뒤 Play를 시작한다. physics가 참이면 World에 물리를 더한다.
struct StreamedPrefabGame {
    StreamedPrefabGame(PlacementScene& owner, Span<const uint64> extraLevels, bool plays = false,
                       bool physics = false) noexcept
        : scene(owner), level(owner.env.allocator), prefab(owner.env.allocator),
          extras(owner.env.allocator), rig(owner.env), io(owner.env.allocator), beginsPlay(plays),
          usesPhysics(physics) {
        ready = Start(extraLevels);
    }

    ~StreamedPrefabGame() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
    }

    bool Start(Span<const uint64> extraLevels) noexcept {
        Allocator& allocator = scene.env.allocator;
        CookRig cook(allocator, scene.env.types);
        if (!cook.ready || !CookAsset(scene, cook.prefab, PrefabId, prefab) ||
            !CookAsset(scene, cook.level, LevelId, level)) {
            return false;
        }

        LoaderNode& levelNode = rig.scene.Add(LevelId);
        levelNode.cookedPackage = level.sink.Bytes();
        levelNode.cookedSidecar = level.sidecar.Bytes();
        LoaderNode& prefabNode = rig.scene.Add(PrefabId);
        prefabNode.cookedPackage = prefab.sink.Bytes();
        prefabNode.cookedSidecar = prefab.sidecar.Bytes();
        for (const uint64 id : extraLevels) {
            auto out = UniquePtr<CookOutput>::TryMake(allocator, allocator);
            if (!out || !CookAsset(scene, cook.level, id, *out.Value())) {
                return false;
            }

            LoaderNode& node = rig.scene.Add(id);
            node.cookedPackage = out.Value()->sink.Bytes();
            node.cookedSidecar = out.Value()->sidecar.Bytes();
            if (!extras.TryPushBack(Move(out.Value()))) {
                return false;
            }
        }

        if (!rig.Cook()) {
            return false;
        }

        for (usize index = 0; index < rig.scene.FileCount(); ++index) {
            if (!rig.scene.SidecarAt(index).IsEmpty() &&
                !io.Add(rig.scene.SidecarPathAt(index), rig.scene.SidecarAt(index).View())) {
                return false;
            }
        }

        rig.config.streamedIo = &io;
        return rig.Start() && StartWorld() && OpenMap();
    }

    bool StartWorld() noexcept {
        subsystems[0] = LevelLoader::Type();
        subsystems[1] = PrefabSubsystem::Type();
        subsystems[2] = WorldStreamingSubsystem::Type();
        subsystems[3] = LevelInstanceSubsystem::Type();
        subsystems[4] = WorldSaveSubsystem::Type();
        subsystems[5] = PhysicsWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "PrefabStreamingGame";
        desc.kind = WorldKind::Game;
        desc.context = {0x50535447ull, 1};
        desc.objects.names = &scene.names;
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, usesPhysics ? 6 : 5);
        desc.outerSubsystems = outer;
        auto made = UniquePtr<World>::TryMake(scene.env.allocator, scene.env.allocator,
                                              scene.env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        loader = world->GetSubsystem<LevelLoader>();
        prefabs = world->GetSubsystem<PrefabSubsystem>();
        streaming = world->GetSubsystem<WorldStreamingSubsystem>();
        instances = world->GetSubsystem<LevelInstanceSubsystem>();
        save = world->GetSubsystem<WorldSaveSubsystem>();
        return loader != nullptr && prefabs != nullptr && streaming != nullptr &&
               instances != nullptr && save != nullptr && loader->BindManager(*rig.manager) &&
               prefabs->BindManager(*rig.manager) && world->AddStreamingSourceProvider(source);
    }

    // World를 끝내고 같은 맵을 새 World에서 연다.
    bool Restart() noexcept {
        if (!world->Shutdown()) {
            return false;
        }

        world.Reset();
        return StartWorld() && OpenMap();
    }

    // 게임이 prefab을 level에 만든다. lease는 남기지 않는다.
    ObjectHandle SpawnInto(ObjectHandle target, const Guid& instance, const Vec3d& at) noexcept {
        auto lease = rig.manager->AcquireResidentLease(FixedId(PrefabId));
        if (!lease) {
            return {};
        }

        SpawnPrefabParams params;
        params.level = target;
        params.transform = At(at.x, at.y, at.z);
        params.instanceGuid = instance;
        auto spawned = SpawnPrefab(*prefabs->Prefabs(), lease.Value(), params);
        return spawned && spawned.Value().actors.Size() == 1 ? spawned.Value().actors[0]
                                                             : ObjectHandle{};
    }

    bool OpenMap() noexcept {
        SoftObjectRef<LevelAsset> map(scene.env.allocator);
        if (!map.TryAssign(FixedId(LevelId), "")) {
            return false;
        }

        LevelLoadOptions options;
        options.main = true;
        auto prepared = loader->PrepareLevelNow(map, options);
        return prepared && AdoptPreparedLevel(*world, Move(prepared.Value())).IsOk() &&
               (!beginsPlay || world->BeginPlay().IsOk());
    }

    // done이 참이 될 때까지 프레임을 진행한다.
    template <class Done>
    bool RunUntil(Done done) noexcept {
        for (uint32 round = 0; round < MaxRounds; ++round) {
            if (!rig.Settle() || !world->Tick(FrameSeconds)) {
                return false;
            }

            if (done()) {
                return true;
            }
        }

        return false;
    }

    // 레벨 인스턴스 levelInstance(없으면 빈 값) 안 instance 배치가 펼친 Actor다(펼치지 않았으면
    // null).
    ObjectHandle ExpandedOf(const Guid& instance, const Guid& levelInstance) const noexcept {
        PrefabWorld& owner = *prefabs->Prefabs();
        const PrefabInstanceRecord* record = owner.FindInstance(
            owner.FindInstanceByGuid(PrefabInstanceKey(levelInstance, instance)));
        return record != nullptr && record->actors.Size() == 1 ? record->actors[0] : ObjectHandle{};
    }

    // World에 있는 스트리밍 셀 Level 수다.
    uint32 CellCount() const noexcept {
        uint32 count = 0;
        world->ForEachLevel([&](ObjectHandle level) noexcept {
            auto cell = world->GetLevelStreamingCell(level);
            count += cell && cell.Value() != NoStreamingCell ? 1 : 0;
        });
        return count;
    }

    PlacementScene& scene;
    CookOutput level;
    CookOutput prefab;
    Array<UniquePtr<CookOutput>> extras;
    asset_test::ManagerRig rig;
    asset_test::GateStreamedIo io;
    PointSource source;
    WorldSubsystemType subsystems[6];
    OuterSubsystemLookup outer;
    UniquePtr<World> world;
    LevelLoader* loader = nullptr;
    PrefabSubsystem* prefabs = nullptr;
    WorldStreamingSubsystem* streaming = nullptr;
    LevelInstanceSubsystem* instances = nullptr;
    WorldSaveSubsystem* save = nullptr;
    bool beginsPlay = false;
    bool usesPhysics = false;
    bool ready = false;
};

} // namespace rocks::prefab_streaming_game_test
