#include "StreamingWorldTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Primitives/ShapeLineList.h>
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
constexpr double AngleTolerance = 1.0e-6;

struct SourceWorld {
    explicit SourceWorld(WorldKind kind) noexcept : modules(types, allocator) {
        WorldDesc desc;
        desc.name = "StreamingSourceComponent";
        desc.context = {0x5353434f4d50ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        desc.objects.names = &names;
        if (!names.Initialize() || !RegisterWorldTypes(modules) ||
            !RegisterWorldStreamingTypes(modules)) {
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
        CHECK(names.Shutdown().IsOk());
    }

    // 지금 모이는 소스 수다. 모으지 못하면 큰 값이다.
    usize SourceCount() noexcept {
        Array<StreamingSource> sources(allocator);
        return world->CollectStreamingSources(sources) ? sources.Size() : ~usize{0};
    }

    SystemAllocator allocator;
    NamePool names{allocator};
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

// 이 소스의 셀만 묻는다. 묻는 것은 셀을 읽게 하지 않는다.
TEST(StreamingSourceComponent_AnswersCompletion) {
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && RegisterWorldStreamingTypes(scene.modules));
    scene.control.instant = false;
    scene.provider.count = 0;
    World& world = *scene.world;
    const ObjectHandle actor = SpawnAt(world, Vec3d(CellSpacing, 0.0, 0.0), Quatd::Identity());
    REQUIRE(!actor.IsNull());
    auto source = world.AddComponent<StreamingSourceComponent>(actor);
    REQUIRE(source);
    // 답이 참이면 1, 거짓이면 0, 오류면 -1이다.
    const auto asked = [&]() noexcept {
        const auto answer = world.With<StreamingSourceComponent>(
            source.Value(), [](const StreamingSourceComponent& value) noexcept {
                return value.IsStreamingCompleted();
            });
        return answer ? static_cast<int32>(answer.Value()) : -1;
    };
    CHECK(asked() == 0);
    REQUIRE(scene.Frame());
    CHECK(asked() == 0 && scene.control.cells[1].starts == 1);
    scene.control.cells[1].ready = true;
    REQUIRE(scene.Frame());
    CHECK(asked() == 1);

    // 옮긴 자리의 셀은 아직 읽지 않았다.
    REQUIRE(world.With<Actor>(actor, [&](Actor& value) noexcept {
        return world.With<SceneComponent>(value.RootComponent(), [](SceneComponent& root) noexcept {
            return root.SetRelativeLocation(Vec3d{});
        });
    }));
    CHECK(asked() == 0 && scene.control.cells[0].starts == 0);
    REQUIRE(world.With<StreamingSourceComponent>(
        source.Value(),
        [](StreamingSourceComponent& value) noexcept { value.SetStreamingSourceEnabled(false); }));
    CHECK(asked() == 1);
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
    auto north = fixture.names.TryIntern("North");
    auto south = fixture.names.TryIntern("South");
    REQUIRE(north && south);
    const Name grids[] = {north.Value(), south.Value()};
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
    CHECK(AngularDistance(made.rotation, turned) < AngleTolerance);
    CHECK(made.targetState == StreamingSourceTargetState::Activated);
    CHECK(made.priority == StreamingSourcePriority::High);
    CHECK(made.targetBehavior == StreamingSourceTargetBehavior::Exclude);
    CHECK(made.owner == source.Value());
    REQUIRE(made.targetGrids.Size() == 2);
    CHECK(made.targetGrids[0] == north.Value() && made.targetGrids[1] == south.Value());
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
    CHECK(sources[0].rotation == Quatd::Identity());
}

TEST(StreamingSourceComponent_KeepsItsSourceWithoutRootOrActivation) {
    SourceWorld fixture(WorldKind::Game);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    const ObjectHandle actor = SpawnAt(world, Vec3d(10.0, 0.0, 0.0), Quatd::Identity());
    REQUIRE(!actor.IsNull());
    auto source = world.AddComponent<StreamingSourceComponent>(actor);
    REQUIRE(source);
    // Component의 활성은 소스와 상관없다.
    REQUIRE(world.With<StreamingSourceComponent>(
        source.Value(),
        [](StreamingSourceComponent& value) noexcept { return value.SetEnabled(false); }));
    CHECK(fixture.SourceCount() == 1);

    // 뿌리만 없애면 원점에서 낸다.
    auto root =
        world.With<Actor>(actor, [](const Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root && world.DestroyComponent(root.Value()) && world.Settle());
    Array<StreamingSource> sources(fixture.allocator);
    REQUIRE(world.CollectStreamingSources(sources));
    REQUIRE(sources.Size() == 1);
    CHECK(sources[0].location == Vec3d(0.0, 0.0, 0.0));
}

TEST(StreamingSourceComponent_RejectsForeignNamesAndNonFiniteShapes) {
    SourceWorld fixture(WorldKind::Game);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto source = world.AddComponent<StreamingSourceComponent>(actor.Value());
    REQUIRE(source);
    NamePool foreign(fixture.allocator);
    REQUIRE(foreign.Initialize());
    auto stranger = foreign.TryIntern("Stranger");
    REQUIRE(stranger);
    REQUIRE(world.With<StreamingSourceComponent>(
        source.Value(), [&](StreamingSourceComponent& value) noexcept {
            const Name name = stranger.Value();
            CHECK(!value.SetTargetGrids(Span<const Name>(&name, 1)));
            CHECK(value.TargetGrids().Size() == 0);
            StreamingSourceShape shape;
            shape.radius = platform::PlatformMath::QuietNaN<float>();
            CHECK(!value.SetShapes(Span<const StreamingSourceShape>(&shape, 1)));
            shape.radius = StreamingSourceShape::DefaultRadius;
            shape.location.x = platform::PlatformMath::QuietNaN<double>();
            CHECK(!value.SetShapes(Span<const StreamingSourceShape>(&shape, 1)));
            CHECK(value.Shapes().Size() == 0);
        }));
}

TEST(StreamingSourceComponent_RegistersInGameWorldsOnly) {
    for (const WorldKind kind :
         {WorldKind::Game, WorldKind::Tryout, WorldKind::Editor, WorldKind::Preview}) {
        const bool plays = kind == WorldKind::Game || kind == WorldKind::Tryout;
        SourceWorld fixture(kind);
        REQUIRE(fixture.world);
        World& world = *fixture.world;
        auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        auto source = world.AddComponent<StreamingSourceComponent>(actor.Value());
        REQUIRE(source);
        CHECK(fixture.SourceCount() == (plays ? 1u : 0u));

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
    REQUIRE(rig.Edit("defaultVisualizerLoadingRange", int32{500}));
    CHECK(rig.Of<StreamingSourceComponent>([](const StreamingSourceComponent& value) noexcept {
        return !value.IsStreamingSourceEnabled() &&
               value.TargetState() == StreamingSourceTargetState::Loaded &&
               value.DefaultVisualizerLoadingRange() == 500;
    }));

    EditRecorder recorder(rig);
    REQUIRE(recorder.ready);
    REQUIRE(rig.EditEnum("targetBehavior", StreamingSourceTargetBehavior::Exclude));
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<StreamingSourceComponent>([](const StreamingSourceComponent& value) noexcept {
        return value.TargetBehavior() == StreamingSourceTargetBehavior::Include;
    }));
}

namespace {

constexpr double LineTolerance = 1.0e-3;

// source를 고르면 그릴 선을 모은다.
bool CollectLines(World& world, ObjectHandle source, ShapeLineList& lines) noexcept {
    lines.Clear();
    return world
               .With<StreamingSourceComponent>(source,
                                               [&](const StreamingSourceComponent& value) noexcept {
                                                   value.AppendEditorSelectionLines(lines);
                                               })
               .IsOk() &&
           !lines.HasFailed();
}

// 선이 있고, 선의 끝이 모두 center에서 radius만큼 떨어졌는지다.
bool IsSphere(const ShapeLineList& lines, const Vec3d& center, double radius) noexcept {
    for (const ShapeLine& line : lines.Lines()) {
        if (math::Abs((line.start - center).Length() - radius) > LineTolerance ||
            math::Abs((line.end - center).Length() - radius) > LineTolerance) {
            return false;
        }
    }

    return !lines.Lines().IsEmpty();
}

} // namespace

TEST(StreamingSourceComponent_DrawsItsRange) {
    SourceWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    const Vec3d place(100.0, -50.0, 25.0);
    const Quatd turned = Rotator<double>(0.0, QuarterTurn, 0.0).ToQuaternion();
    const ObjectHandle actor = SpawnAt(world, place, turned);
    REQUIRE(!actor.IsNull());
    auto source = world.AddComponent<StreamingSourceComponent>(actor);
    REQUIRE(source);
    ShapeLineList lines(fixture.allocator);

    // 모양이 없으면 미리보기 반지름의 구 하나다. 꺼도 그린다.
    int32 range = 0;
    REQUIRE(world.With<StreamingSourceComponent>(source.Value(),
                                                 [&](StreamingSourceComponent& value) noexcept {
                                                     CHECK(value.HasEditorSelectionLines());
                                                     range = value.DefaultVisualizerLoadingRange();
                                                     value.SetStreamingSourceEnabled(false);
                                                 }));
    CHECK(range == 10'000);
    REQUIRE(CollectLines(world, source.Value(), lines));
    CHECK(IsSphere(lines, place, static_cast<double>(range)));
    CHECK(lines.Lines()[0].color == Color::White() && !lines.Lines()[0].isForeground);

    const auto setShape = [&](const StreamingSourceShape& shape) noexcept {
        return world
            .With<StreamingSourceComponent>(source.Value(),
                                            [&](StreamingSourceComponent& value) noexcept {
                                                return value.SetShapes(
                                                    Span<const StreamingSourceShape>(&shape, 1));
                                            })
            .IsOk();
    };

    // 배율은 미리보기 반지름에 곱한다.
    StreamingSourceShape shape;
    shape.loadingRangeScale = 0.5f;
    REQUIRE(setShape(shape) && CollectLines(world, source.Value(), lines));
    CHECK(IsSphere(lines, place, static_cast<double>(range) * 0.5));

    // 모양의 자리는 소유 Actor의 회전을 따른다(+X가 +Y로 돈다). 360도 부채꼴은 구다.
    shape.useGridLoadingRange = false;
    shape.radius = 700.0f;
    shape.location = Vec3d(300.0, 0.0, 0.0);
    shape.isSector = true;
    shape.sectorAngle = 360.0f;
    const Vec3d center = place + Vec3d(0.0, 300.0, 0.0);
    REQUIRE(setShape(shape) && CollectLines(world, source.Value(), lines));
    CHECK(IsSphere(lines, center, 700.0));

    // 부채꼴은 꼭짓점이 모양의 자리이고, +Y 축에서 반각(30도) 안에 있다.
    shape.sectorAngle = 60.0f;
    REQUIRE(setShape(shape) && CollectLines(world, source.Value(), lines));
    const double edge = 700.0 * math::Cos(math::DegreesToRadians(30.0));
    bool touchesApex = false;
    bool touchesTip = false;
    bool stays = true;
    const auto visit = [&](const Vec3d& point) noexcept {
        const Vec3d offset = point - center;
        const double length = offset.Length();
        touchesApex = touchesApex || length <= LineTolerance;
        touchesTip = touchesTip || math::Abs(offset.y - 700.0) <= LineTolerance;
        stays = stays &&
                (length <= LineTolerance || (length <= 700.0 + LineTolerance &&
                                             offset.y >= edge * length / 700.0 - LineTolerance));
    };
    for (const ShapeLine& line : lines.Lines()) {
        visit(line.start);
        visit(line.end);
    }

    CHECK(touchesApex && touchesTip && stays);

    // 비어 있는 모양은 그리지 않는다.
    shape.sectorAngle = 0.0f;
    REQUIRE(setShape(shape) && CollectLines(world, source.Value(), lines));
    CHECK(lines.Lines().IsEmpty());
}

TEST(StreamingSourceComponent_DrawsAtOriginWithoutRoot) {
    SourceWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.world);
    auto actor = fixture.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto source = fixture.world->AddComponent<StreamingSourceComponent>(actor.Value());
    REQUIRE(source);
    ShapeLineList lines(fixture.allocator);
    REQUIRE(CollectLines(*fixture.world, source.Value(), lines));
    CHECK(IsSphere(lines, Vec3d(), 10'000.0));

    // World 밖의 컴포넌트는 아무것도 그리지 않는다.
    StreamingSourceComponent loose(fixture.allocator);
    lines.Clear();
    loose.AppendEditorSelectionLines(lines);
    CHECK(lines.Lines().IsEmpty() && !lines.HasFailed());
}
#endif

} // namespace rocks::streaming_source_component_tests_file
