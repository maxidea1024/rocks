#include "../../../Runtime/AssetRuntime/Tests/GateStreamedIoTestSupport.h"
#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"
#include "PrefabLevelCookTestRig.h"

#include <Base/InitializerList.h>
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

// prefab 배치가 든 셀을 내리고 다시 읽는 시험이다(Docs/Design/WorldStreaming 4.4.3절·5.5절 WS5):
// 옛 셀 Level이 파괴를 기다리는 동안 같은 셀을 다시 바라도 펼친 Actor의 Entity ID와 배치 열쇠가
// 겹치지 않는다.
namespace rocks::prefab_streaming_runtime_tests_file {

using namespace prefab_level_cook_test;

namespace {

// 기본 격자에서 두 배치가 서로의 로드 범위 밖인 자리(cm)다.
constexpr double DistantX = 1000000.0;
constexpr double FrameSeconds = 1.0 / 60.0;
// 에셋 읽기와 셀 준비를 끝까지 돌리는 횟수 상한이다.
constexpr uint32 MaxRounds = 32;

// 배치 둘이 있는 스트리밍 레벨을 저장한다.
bool SavePlacedCells(PlacementScene& scene) noexcept {
    EditorSide side(scene);
    if (!side.Start(2) || !side.Open()) {
        return false;
    }

    auto close = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    auto distant = side.Place(SecondInstance, At(DistantX, 0.0, 0.0));
    auto enabled = side.world->With<WorldSettings>(
        side.world->LevelWorldSettings(side.level),
        [](WorldSettings& settings) noexcept { settings.streaming.enabled = true; });
    return close && distant && enabled && side.Save().IsOk();
}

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

// 쿠킹한 레벨과 prefab을 올린 게임 World다.
struct StreamedPrefabGame {
    explicit StreamedPrefabGame(PlacementScene& owner) noexcept
        : scene(owner), level(owner.env.allocator), prefab(owner.env.allocator), rig(owner.env),
          io(owner.env.allocator) {
        ready = Start();
    }

    ~StreamedPrefabGame() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
    }

    bool Start() noexcept {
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
        WorldDesc desc;
        desc.name = "PrefabStreamingGame";
        desc.kind = WorldKind::Game;
        desc.context = {0x50535447ull, 1};
        desc.objects.names = &scene.names;
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 3);
        auto made = UniquePtr<World>::TryMake(scene.env.allocator, scene.env.allocator,
                                              scene.env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        loader = world->GetSubsystem<LevelLoader>();
        prefabs = world->GetSubsystem<PrefabSubsystem>();
        streaming = world->GetSubsystem<WorldStreamingSubsystem>();
        return loader != nullptr && prefabs != nullptr && streaming != nullptr &&
               loader->BindManager(*rig.manager) && prefabs->BindManager(*rig.manager) &&
               world->AddStreamingSourceProvider(source);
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

    // instance 배치가 펼친 Actor다(펼치지 않았으면 null).
    ObjectHandle ExpandedOf(const Guid& instance) const noexcept {
        PrefabWorld& owner = *prefabs->Prefabs();
        const PrefabInstanceRecord* record =
            owner.FindInstance(owner.FindInstanceByGuid(PrefabInstanceKey(Guid{}, instance)));
        return record != nullptr && record->actors.Size() == 1 ? record->actors[0] : ObjectHandle{};
    }

    PlacementScene& scene;
    CookOutput level;
    CookOutput prefab;
    asset_test::ManagerRig rig;
    asset_test::GateStreamedIo io;
    PointSource source;
    WorldSubsystemType subsystems[3];
    UniquePtr<World> world;
    LevelLoader* loader = nullptr;
    PrefabSubsystem* prefabs = nullptr;
    WorldStreamingSubsystem* streaming = nullptr;
    bool ready = false;
};

} // namespace

TEST(PrefabStreaming_ReloadsPlacedCellWhileOldLevelLeaves) {
    PlacementScene scene("prefab-streaming-runtime");
    REQUIRE(scene.ready && SavePlacedCells(scene));
    StreamedPrefabGame game(scene);
    REQUIRE(game.ready);
    REQUIRE(game.RunUntil([&]() noexcept { return !game.ExpandedOf(FirstInstance).IsNull(); }));
    CHECK(game.ExpandedOf(SecondInstance).IsNull());
    const ObjectHandle first = game.ExpandedOf(FirstInstance);
    const Guid entity = game.world->GetEntityId(first);
    auto level = game.world->GetActorLevel(first);
    REQUIRE(level);

    // 파괴를 기다리는 동안 다시 바란다.
    REQUIRE(game.world->DestroyLevel(level.Value()));
    REQUIRE(game.RunUntil([&]() noexcept {
        const ObjectHandle again = game.ExpandedOf(FirstInstance);
        return !again.IsNull() && again != first;
    }));
    CHECK(game.world->GetEntityId(game.ExpandedOf(FirstInstance)) == entity);
    CHECK(!game.world->HasLevel(level.Value()));
    CHECK(game.streaming->Stats().failedCells == 0);

    // 멀리 갔다가 돌아와도 같다.
    game.source.location = Vec3d(DistantX, 0.0, 0.0);
    REQUIRE(game.RunUntil([&]() noexcept { return !game.ExpandedOf(SecondInstance).IsNull(); }));
    REQUIRE(game.RunUntil([&]() noexcept { return game.ExpandedOf(FirstInstance).IsNull(); }));
    game.source.location = Vec3d{};
    REQUIRE(game.RunUntil([&]() noexcept { return !game.ExpandedOf(FirstInstance).IsNull(); }));
    CHECK(game.world->GetEntityId(game.ExpandedOf(FirstInstance)) == entity);
    CHECK(game.streaming->Stats().failedCells == 0);
}

} // namespace rocks::prefab_streaming_runtime_tests_file
