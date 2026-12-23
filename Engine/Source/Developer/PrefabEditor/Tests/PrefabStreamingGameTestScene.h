#pragma once

#include "../../../Runtime/AssetRuntime/Tests/GateStreamedIoTestSupport.h"
#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"
#include "PrefabLevelCookTestRig.h"

#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssets/LevelLoader.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Streaming/StreamingSource.h>
#include <World/Streaming/IStreamingSourceProvider.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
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

// 쿠킹한 레벨과 prefab을 올린 게임 World다. extraLevels는 함께 쿠킹해 배포할 다른 레벨이다.
struct StreamedPrefabGame {
    StreamedPrefabGame(PlacementScene& owner, Span<const uint64> extraLevels) noexcept
        : scene(owner), level(owner.env.allocator), prefab(owner.env.allocator),
          extras(owner.env.allocator), rig(owner.env), io(owner.env.allocator) {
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
        WorldDesc desc;
        desc.name = "PrefabStreamingGame";
        desc.kind = WorldKind::Game;
        desc.context = {0x50535447ull, 1};
        desc.objects.names = &scene.names;
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 4);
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
        return loader != nullptr && prefabs != nullptr && streaming != nullptr &&
               instances != nullptr && loader->BindManager(*rig.manager) &&
               prefabs->BindManager(*rig.manager) && world->AddStreamingSourceProvider(source);
    }

    bool OpenMap() noexcept {
        SoftObjectRef<LevelAsset> map(scene.env.allocator);
        if (!map.TryAssign(FixedId(LevelId), "")) {
            return false;
        }

        LevelLoadOptions options;
        options.main = true;
        auto prepared = loader->PrepareLevelNow(map, options);
        return prepared && AdoptPreparedLevel(*world, Move(prepared.Value())).IsOk();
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

    PlacementScene& scene;
    CookOutput level;
    CookOutput prefab;
    Array<UniquePtr<CookOutput>> extras;
    asset_test::ManagerRig rig;
    asset_test::GateStreamedIo io;
    PointSource source;
    WorldSubsystemType subsystems[4];
    UniquePtr<World> world;
    LevelLoader* loader = nullptr;
    PrefabSubsystem* prefabs = nullptr;
    WorldStreamingSubsystem* streaming = nullptr;
    LevelInstanceSubsystem* instances = nullptr;
    bool ready = false;
};

} // namespace rocks::prefab_streaming_game_test
