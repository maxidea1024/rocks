#include "StreamingWorldTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <World/Tests/ComponentEditRig.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <WorldStreaming/StreamingSourceComponent.generated.h>
#include <WorldStreaming/StreamingSourceComponent.h>
#include <WorldStreaming/WorldStreamingModule.h>

// StreamingSourceComponent 시험이다(Docs/Design/WorldStreaming 2.6.4절 — CM11): 소유 Actor의 자리로
// 소스를 내고, 게임 World에 등록된 동안만 내며, 필드마다 setter가 있다.
namespace rocks::streaming_source_component_tests_file {

using namespace streaming_world_test;

namespace {

constexpr double QuarterTurn = 90.0;
constexpr double AngleTolerance = 1.0e-9;

struct SourceWorld {
    explicit SourceWorld(WorldKind kind) noexcept : modules(types, allocator) {
        WorldDesc desc;
        desc.name = "StreamingSourceComponent";
        desc.context = {0x5353434f4d50ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        if (!RegisterWorldTypes(modules) || !RegisterWorldStreamingTypes(modules)) {
            return;
        }

        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made && made.Value()->Initialize()) {
            world = Move(made.Value());
        }
    }

    ~SourceWorld() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // 지금 모이는 소스 수다. 모으지 못하면 큰 값이다.
    usize SourceCount() noexcept {
        Array<StreamingSource> sources(allocator);
        return world->CollectStreamingSources(sources) ? sources.Size() : ~usize{0};
    }

    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration modules;
    UniquePtr<World> world;
};

// place에 뿌리를 둔 Actor를 만든다.
ObjectHandle SpawnAt(World& world, const Vec3d& place, const Quatd& rotation) noexcept {
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return {};
    }

    auto root = world.AddComponent<SceneComponent>(actor.Value());
    const bool placed = root && world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(root.Value());
    }) && world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
        return scene.SetWorldLocationAndRotation(place, rotation);
    });
    return placed ? actor.Value() : ObjectHandle{};
}

} // namespace

TEST(StreamingSourceComponent_LoadsCellsAroundItsActor) {
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && RegisterWorldStreamingTypes(scene.modules));
    scene.provider.count = 0;
    World& world = *scene.world;
    const ObjectHandle actor = SpawnAt(world, Vec3d(CellSpacing, 0.0, 0.0), Quatd::Identity());
    REQUIRE(!actor.IsNull());
    auto source = world.AddComponent<StreamingSourceComponent>(actor);
    REQUIRE(source);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);

    // 읽어만 두게 바꾸면 World에서 뺀다.
    REQUIRE(world.With<StreamingSourceComponent>(
        source.Value(), [](StreamingSourceComponent& value) noexcept {
            value.SetTargetState(StreamingSourceTargetState::Loaded);
        }));
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(1) != StreamingCellState::Activated);
    CHECK(scene.streaming->CellTarget(1) == StreamingCellTarget::Loaded);

    // 끄면 고르지 않고, 다시 켜면 고른다.
    REQUIRE(world.With<StreamingSourceComponent>(
        source.Value(), [](StreamingSourceComponent& value) noexcept {
            value.SetTargetState(StreamingSourceTargetState::Activated);
            value.SetStreamingSourceEnabled(false);
        }));
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);
    REQUIRE(world.With<StreamingSourceComponent>(
        source.Value(),
        [](StreamingSourceComponent& value) noexcept { value.SetStreamingSourceEnabled(true); }));
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);

    // Actor와 함께 사라진다.
    REQUIRE(world.DestroyActor(actor));
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);
}

TEST(StreamingSourceComponent_CopiesItsFields) {
    SourceWorld fixture(WorldKind::Game);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    const Quatd turned = Rotator<double>(0.0, QuarterTurn, 0.0).ToQuaternion();
    const ObjectHandle actor = SpawnAt(world, Vec3d(10.0, 20.0, 30.0), turned);
    REQUIRE(!actor.IsNull());
    auto source = world.AddComponent<StreamingSourceComponent>(actor);
    REQUIRE(source);
    StreamingSourceShape shape;
    shape.useGridLoadingRange = false;
    shape.radius = 700.0f;
    const Name grids[] = {Name()};
    REQUIRE(world.With<StreamingSourceComponent>(
        source.Value(), [&](StreamingSourceComponent& value) noexcept {
            value.SetPriority(StreamingSourcePriority::High);
            value.SetTargetBehavior(StreamingSourceTargetBehavior::Exclude);
            if (auto set = value.SetTargetGrids(Span<const Name>(grids)); !set) {
                return set;
            }

            return value.SetShapes(Span<const StreamingSourceShape>(&shape, 1));
        }));

    Array<StreamingSource> sources(fixture.allocator);
    REQUIRE(world.CollectStreamingSources(sources));
    REQUIRE(sources.Size() == 1);
    const StreamingSource& made = sources[0];
    CHECK(made.location == Vec3d(10.0, 20.0, 30.0));
    CHECK(math::Abs(math::Abs(made.rotation.Dot(turned)) - 1.0) < AngleTolerance);
    CHECK(made.targetState == StreamingSourceTargetState::Activated);
    CHECK(made.priority == StreamingSourcePriority::High);
    CHECK(made.targetBehavior == StreamingSourceTargetBehavior::Exclude);
    CHECK(made.targetGrids.Size() == 1);
    REQUIRE(made.shapes.Size() == 1);
    CHECK(!made.shapes[0].useGridLoadingRange && made.shapes[0].radius == 700.0f);
    CHECK(!made.blockOnSlowLoading && !made.force2D);
}

TEST(StreamingSourceComponent_UsesOriginWithoutRoot) {
    SourceWorld fixture(WorldKind::Tryout);
    REQUIRE(fixture.world);
    auto actor = fixture.world->SpawnActor<Actor>();
    REQUIRE(actor);
    REQUIRE(fixture.world->AddComponent<StreamingSourceComponent>(actor.Value()));
    Array<StreamingSource> sources(fixture.allocator);
    REQUIRE(fixture.world->CollectStreamingSources(sources));
    REQUIRE(sources.Size() == 1);
    CHECK(sources[0].location == Vec3d(0.0, 0.0, 0.0));
}

TEST(StreamingSourceComponent_RegistersInGameWorldsOnly) {
    for (const WorldKind kind : {WorldKind::Game, WorldKind::Tryout, WorldKind::Editor}) {
        SourceWorld fixture(kind);
        REQUIRE(fixture.world);
        World& world = *fixture.world;
        auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        auto source = world.AddComponent<StreamingSourceComponent>(actor.Value());
        REQUIRE(source);
        CHECK(fixture.SourceCount() == (kind == WorldKind::Editor ? 0u : 1u));

        // 빼면 목록에 남지 않는다.
        REQUIRE(world.DestroyComponent(source.Value()));
        REQUIRE(world.Settle());
        CHECK(fixture.SourceCount() == 0);
    }
}

#if ROCKS_WITH_EDITOR_DATA
TEST(StreamingSourceComponent_EditsFields) {
    using namespace component_edit_test_support;
    // 소스를 모을 때 읽는 필드다. componentTags와 tickSettings는 Component의 것이다.
    constexpr const char* FieldsWithoutApply[] = {"componentTags_",  "streamingSourceEnabled_",
                                                  "targetState_",    "priority_",
                                                  "targetBehavior_", "targetGrids_",
                                                  "shapes_"};
    ComponentEditRig rig;
    REQUIRE(rig.ready && RegisterWorldStreamingTypes(rig.modules));
    CHECK(BrokenEditFields<StreamingSourceComponent>(rig, FieldsWithoutApply) == 0);
    REQUIRE(rig.Add<StreamingSourceComponent>());
    REQUIRE(rig.Edit("streamingSourceEnabled", false));
    REQUIRE(rig.EditEnum("targetState", StreamingSourceTargetState::Loaded));
    CHECK(rig.Of<StreamingSourceComponent>([](const StreamingSourceComponent& value) noexcept {
        return !value.IsStreamingSourceEnabled() &&
               value.TargetState() == StreamingSourceTargetState::Loaded;
    }));

    EditRecorder recorder(rig);
    REQUIRE(recorder.ready);
    REQUIRE(rig.EditEnum("targetBehavior", StreamingSourceTargetBehavior::Exclude));
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<StreamingSourceComponent>([](const StreamingSourceComponent& value) noexcept {
        return value.TargetBehavior() == StreamingSourceTargetBehavior::Include;
    }));
}
#endif

} // namespace rocks::streaming_source_component_tests_file
