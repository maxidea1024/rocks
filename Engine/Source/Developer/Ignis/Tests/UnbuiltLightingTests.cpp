// 다시 구워야 하는 물체 세기 시험이다(Docs/Design/Ignis 14.16.7절 "다시 구워야 함" — IG7f1): 굽지
// 않은 레벨, 올린 자료, 라이트맵을 받지 않는 물체, 월드 설정, 나눠 세기, 자료를 기다리는 동안.
#include "../../../Runtime/StaticLightingWorld/Tests/LevelLightingRegistryFixture.h"
#include "IgnisAssemblyMeshFixture.h"
#include "IgnisExtractFixture.h"

#include <Ignis/FindBakedObjectTexelMark.h>
#include <Ignis/IgnisValidityProvider.h>
#include <Ignis/UnbuiltLighting.h>
#include <Ignis/UnbuiltLightingCounter.h>
#include <Ignis/UnbuiltLightmapResolution.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

using namespace rocks;
namespace unbuilt_lighting_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;
using namespace rocks::lighting_registry_test;

namespace {

// 칸막이 없는 Cornell box의 물체 수다.
constexpr usize PartCount = CornellPartCount - 1;
constexpr uint32 MaxWaitFrames = 100;

// hook을 거는 구간이다.
struct InstalledProvider {
    explicit InstalledProvider(IgnisValidityProvider& provider) noexcept
        : previous(SetLightingValidityProvider(&provider)) {
    }

    ~InstalledProvider() {
        (void)SetLightingValidityProvider(previous);
    }

    InstalledProvider(const InstalledProvider&) = delete;
    InstalledProvider& operator=(const InstalledProvider&) = delete;

    LightingValidityProvider* previous;
};

// 등록부를 가진 World에 편입한 Cornell box다. 자료 LitAId는 바닥과 천장 광원만 굽었다.
struct UnbuiltScene {
    UnbuiltScene() noexcept : lit(fixture.env), provider(fixture.set), installed(provider) {
        ready = fixture.ready && RegisterStaticLightingTypes(fixture.env.modules).IsOk() &&
                fixture.Build() && Cook() && MakeWorld();
    }

    bool Cook() noexcept {
        floorKey = fixture.PartKey(CornellPart::Floor);
        LitSpec spec;
        spec.id = LitAId;
        spec.instanceKey = floorKey;
        spec.lightKey = fixture.KeyOf(fixture.box.light);
        return lit.Cook(Span<const LitSpec>(&spec, 1));
    }

    // 자료 없이 편입한다.
    bool MakeWorld() noexcept {
        lit.worldKind = WorldKind::Editor;
        if (!lit.MakeAuthor() || !lit.MakeWorld(true)) {
            return false;
        }

        auto authored = lit.author->CreateLevel("CornellBox");
        if (!authored) {
            return false;
        }

        // 에디터 World는 레벨과 함께 WorldSettings를 만든다.
        if (!BuildCornellBox(*lit.author, authored.Value(), fixture.mesh, Materials,
                             CornellBoxOptions{})) {
            return false;
        }

        level = lit.Adopt(AuthoredLevel{authored.Value(), {}}, 0, {}, true);
        return !level.IsNull();
    }

    World& GetWorld() noexcept {
        return *lit.world;
    }

    // 셸의 한 프레임이다.
    void Frame(uint32 actors = UnbuiltLightingCounter::DefaultActors) noexcept {
        provider.Update();
        CHECK(lit.registry->UpdateValidity());
        counter.Update(GetWorld(), provider, actors);
    }

    // 에셋을 다 읽고 셀 때까지 프레임을 돌린다.
    bool Count() noexcept {
        for (uint32 frame = 0; frame < MaxWaitFrames; ++frame) {
            Frame();
            if (provider.PendingCount() == 0 && !counter.IsCounting()) {
                return true;
            }
        }

        return false;
    }

    bool LoadLighting(uint64 id) noexcept {
        return GetWorld().SetLevelLightingData(level, FixedId(id)) && lit.rig.Settle();
    }

    template <class Fn>
    bool EditPart(CornellPart part, Fn&& edit) noexcept {
        const ObjectHandle component = lit.FindComponent(fixture.PartKey(part));
        counter.Request();
        return static_cast<bool>(GetWorld().With<StaticMeshComponent>(component, edit));
    }

    template <class Fn>
    bool EditSettings(Fn&& edit) noexcept {
        return static_cast<bool>(GetWorld().WithWorldSettings<WorldSettings>(edit));
    }

    bool HasCount(usize primitives, usize lights) noexcept {
        const UnbuiltLighting& count = counter.Count();
        const bool same = count.primitives == primitives && count.lights == lights;
        if (!same) {
            printf("  unbuilt %llu + %llu, expected %llu + %llu\n",
                   static_cast<unsigned long long>(count.primitives),
                   static_cast<unsigned long long>(count.lights),
                   static_cast<unsigned long long>(primitives),
                   static_cast<unsigned long long>(lights));
        }

        return same;
    }

    Fixture fixture;
    RegistryScene lit;
    IgnisValidityProvider provider;
    InstalledProvider installed;
    UnbuiltLightingCounter counter;
    LightBakeKey floorKey;
    ObjectHandle level;
    bool ready = false;
};

} // namespace

// 굽지 않은 레벨은 모두 센다. 메시를 읽기 전에는 앞선 수(0)를 둔다. 달라진 것이 없으면 다시 세지
// 않는다.
TEST(UnbuiltLighting_CountsNeverBakedLevel) {
    UnbuiltScene scene;
    REQUIRE(scene.ready);
    UnbuiltLightingCounter& counter = scene.counter;
    CHECK(counter.IsCounting());
    scene.Frame();
    CHECK(scene.provider.PendingCount() > 0u);
    CHECK(counter.SweepCount() == 0u && !counter.IsCounting() && scene.HasCount(0, 0));
    scene.Frame();
    CHECK(counter.SweepCount() == 1u && !counter.IsCounting() && scene.HasCount(PartCount, 1));
    CHECK(counter.Count().Total() == PartCount + 1);
    scene.Frame();
    CHECK(counter.SweepCount() == 1u);

    counter.Clear();
    CHECK(scene.HasCount(0, 0) && counter.IsCounting());
    scene.Frame();
    CHECK(scene.HasCount(PartCount, 1));
}

// 밀도 보기의 해상도다(14.19.3절): 여백을 뺀 값이고, 굽지 않는 물체와 설정은 0이다. 메시를 읽기
// 전에는 0으로 답하고 읽을 일로 적는다.
TEST(UnbuiltLighting_FindsTheLightmapResolution) {
    UnbuiltScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle floor = scene.lit.FindComponent(scene.floorKey);
    const auto resolution = [&]() noexcept {
        return FindUnbuiltLightmapResolution(scene.GetWorld(), scene.provider, floor);
    };
    const auto overrideWith = [&](int32 value) noexcept {
        bool changed = false;
        CHECK(scene.EditPart(CornellPart::Floor, [&](StaticMeshComponent& component) noexcept {
            component.SetOverrideLightMapRes(true);
            changed = component.SetOverriddenLightMapRes(value).IsOk();
        }));
        return changed;
    };
    CHECK(resolution() == 0u);
    CHECK(scene.provider.PendingCount() > 0u);
    REQUIRE(scene.Count());
    CHECK(resolution() > 0u);
    REQUIRE(overrideWith(64));
    CHECK(resolution() == 62u);
    REQUIRE(overrideWith(4));
    CHECK(resolution() == 2u);

    // 구운 결과가 있어도 같은 답이다(누가 묻는지는 런타임이 가린다).
    REQUIRE(scene.LoadLighting(LitAId));
    CHECK(resolution() == 2u);

    REQUIRE(scene.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceVolumeLightmapsOnly = true; }));
    CHECK(resolution() == 0u);
    REQUIRE(scene.EditSettings([](WorldSettings& settings) noexcept {
        settings.forceVolumeLightmapsOnly = false;
        settings.forceNoPrecomputedLighting = true;
    }));
    CHECK(resolution() == 0u);
    REQUIRE(scene.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceNoPrecomputedLighting = false; }));
    CHECK(resolution() == 2u);

    // Movable은 받지 않지만, 표면 라이트맵을 강제하면 굽기처럼 받는다.
    REQUIRE(scene.EditPart(CornellPart::Floor, [](StaticMeshComponent& component) noexcept {
        component.SetMobility(ComponentMobility::Movable);
    }));
    CHECK(resolution() == 0u);
    REQUIRE(scene.EditPart(CornellPart::Floor, [](StaticMeshComponent& component) noexcept {
        component.SetLightmapType(LightmapType::ForceSurface);
    }));
    CHECK(resolution() == 2u);

    // 광원과 없는 컴포넌트는 받지 않는다.
    CHECK(FindUnbuiltLightmapResolution(scene.GetWorld(), scene.provider, ObjectHandle{}) == 0u);
}

// texel 상태 보기에서 물체 전체를 칠할 상태다(14.19.6절). 목록에 있는 가장 앞 LOD의 것이고,
// 목록에 없는 물체는 상태가 없다.
TEST(UnbuiltLighting_FindsTheObjectTexelMark) {
    UnbuiltScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle floor = scene.lit.FindComponent(scene.floorKey);
    ignis::LightmapTexelMarkSet marks(scene.fixture.env.allocator);
    CHECK(FindBakedObjectTexelMark(world, marks, floor) == ignis::LightmapTexelMark::Outside);

    // 앞뒤에 다른 물체를 두어 찾기를 확인한다.
    LightBakeKey last = scene.floorKey;
    last.high = NumericLimits<uint64>::Max();
    LightBakeKey first;
    ignis::LightmapTexelMarkObject lod0;
    lod0.key = scene.floorKey;
    lod0.invalidTexels = 4;
    ignis::LightmapTexelMarkObject lod1 = lod0;
    lod1.lod = 1;
    lod1.validTexels = 9;
    ignis::LightmapTexelMarkObject before = lod1;
    before.key = first;
    ignis::LightmapTexelMarkObject after = lod1;
    after.key = last;
    const ignis::LightmapTexelMarkObject objects[] = {before, lod0, lod1, after};
    for (const ignis::LightmapTexelMarkObject& object : objects) {
        REQUIRE(marks.objects.TryPushBack(object));
    }

    REQUIRE((LightBakeKeyLess(first, scene.floorKey) && LightBakeKeyLess(scene.floorKey, last)));
    CHECK(FindBakedObjectTexelMark(world, marks, floor) == ignis::LightmapTexelMark::Invalid);
    const ObjectHandle ceiling =
        scene.lit.FindComponent(scene.fixture.PartKey(CornellPart::Ceiling));
    CHECK(FindBakedObjectTexelMark(world, marks, ceiling) == ignis::LightmapTexelMark::Outside);
    CHECK(FindBakedObjectTexelMark(world, marks, {}) == ignis::LightmapTexelMark::Outside);
}

// 올린 자료에 있는 바닥과 광원은 빠진다. 자료를 기다리는 동안에는 앞선 수가 그대로다. 자료를
// 내리면 다시 는다.
TEST(UnbuiltLighting_FollowsLightingData) {
    UnbuiltScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount, 1));

    REQUIRE(scene.GetWorld().SetLevelLightingData(scene.level, FixedId(LitAId)));
    REQUIRE(scene.lit.registry->Stats().pending == 1u);
    const uint64 sweeps = scene.counter.SweepCount();
    scene.Frame();
    CHECK(scene.counter.SweepCount() == sweeps && !scene.counter.IsCounting());
    CHECK(scene.HasCount(PartCount, 1));

    REQUIRE(scene.lit.rig.Settle());
    REQUIRE(scene.lit.registry->IsRegistered(scene.level));
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount - 1, 0));

    UnbuiltLightingObjects affected;
    REQUIRE(FindUnbuiltLighting(scene.GetWorld(), scene.provider,
                                Span<const ObjectHandle>(&scene.level, 1), affected));
    CHECK(affected.primitives.Size() == PartCount - 1 && affected.lights.IsEmpty());
    CHECK(!affected.primitives.Contains(scene.lit.FindComponent(scene.floorKey)));

    // 영구 Level의 물체는 굽지 않는다.
    const ObjectHandle persistent = scene.GetWorld().PersistentLevel();
    REQUIRE(FindUnbuiltLighting(scene.GetWorld(), scene.provider,
                                Span<const ObjectHandle>(&persistent, 1), affected));
    CHECK(affected.primitives.IsEmpty() && affected.lights.IsEmpty());

    REQUIRE(scene.GetWorld().SetLevelLightingData(scene.level, AssetId{}));
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount, 1));
}

// 라이트맵을 받지 않는 물체는 세지 않는다. 추출의 규칙과 같다.
TEST(UnbuiltLighting_SkipsPrimitivesWithoutLightmaps) {
    UnbuiltScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditPart(CornellPart::Floor, [](StaticMeshComponent& mesh) noexcept {
        mesh.SetLightmapType(LightmapType::ForceVolumetric);
    }));
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount - 1, 1));

    REQUIRE(scene.EditPart(CornellPart::Ceiling, [](StaticMeshComponent& mesh) noexcept {
        mesh.SetMobility(ComponentMobility::Movable);
    }));
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount - 2, 1));

    REQUIRE(scene.EditPart(CornellPart::Ceiling, [](StaticMeshComponent& mesh) noexcept {
        mesh.SetLightmapType(LightmapType::ForceSurface);
    }));
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount - 1, 1));

    REQUIRE(scene.EditPart(CornellPart::Back,
                           [](StaticMeshComponent& mesh) noexcept { mesh.SetVisibility(false); }));
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount - 2, 1));

    // 메시가 없거나 읽을 수 없으면 그릴 것도 구울 것도 없다.
    SoftObjectRef<StaticMesh> missing(scene.fixture.env.allocator);
    REQUIRE(missing.TryAssign(MissingMesh, ""));
    REQUIRE(scene.EditPart(CornellPart::Left, [&](StaticMeshComponent& mesh) noexcept {
        return mesh.SetStaticMesh(missing);
    }));
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount - 3, 1));

    // Movable 광원은 굽지 않는다.
    const ObjectHandle light =
        scene.lit.FindComponent(scene.fixture.KeyOf(scene.fixture.box.light));
    REQUIRE(scene.GetWorld().With<LightComponent>(light, [](LightComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Movable);
    }));
    scene.counter.Request();
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount - 3, 0));
}

// 조립 메시는 구워도 라이트맵이 생기지 않으므로 세지 않는다. 해상도를 정해도 같다.
TEST(UnbuiltLighting_SkipsAssemblyMeshes) {
    UnbuiltScene scene;
    REQUIRE(scene.ready);
    AssemblyMeshAssets assets;
    REQUIRE(MakeAssemblyMesh(scene.fixture, assets));
    SoftObjectRef<StaticMesh> mesh(scene.fixture.env.allocator);
    REQUIRE(mesh.TryAssign(assets.root, ""));
    REQUIRE(scene.EditPart(CornellPart::Floor, [&](StaticMeshComponent& value) noexcept {
        value.SetOverrideLightMapRes(true);
        return value.SetStaticMesh(mesh);
    }));
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount - 1, 1));
    CHECK(FindUnbuiltLightmapResolution(scene.GetWorld(), scene.provider,
                                        scene.lit.FindComponent(scene.floorKey)) == 0u);
}

// 스플라인으로 휘는 메시도 정적 메시처럼 센다(EngineRuntime 46.7절). 메시가 없으면 세지 않는다.
TEST(UnbuiltLighting_CountsSplineMeshes) {
    UnbuiltScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Count());
    World& world = scene.GetWorld();
    SpawnParams params;
    params.level = scene.level;
    auto actor = world.SpawnActor<Actor>(params);
    REQUIRE(static_cast<bool>(actor));
    auto component = world.AddComponent<SplineMeshComponent>(actor.Value());
    REQUIRE(static_cast<bool>(component));
    scene.counter.Request();
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount, 1));
    SoftObjectRef<StaticMesh> mesh(scene.fixture.env.allocator);
    REQUIRE(mesh.TryAssign(scene.fixture.mesh, ""));
    REQUIRE(world.With<SplineMeshComponent>(
        component.Value(),
        [&](SplineMeshComponent& value) noexcept { return value.SetStaticMesh(mesh); }));
    scene.counter.Request();
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount + 1, 1));
}

// 월드 설정: 볼륨 강제는 메시만 빼고, 굽지 않는 World는 0이다.
TEST(UnbuiltLighting_FollowsWorldSettings) {
    UnbuiltScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceVolumeLightmapsOnly = true; }));
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(0, 1));

    REQUIRE(scene.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceNoPrecomputedLighting = true; }));
    scene.Frame();
    CHECK(scene.HasCount(0, 0) && !scene.counter.IsCounting());
    UnbuiltLightingObjects affected;
    REQUIRE(FindUnbuiltLighting(scene.GetWorld(), scene.provider, {}, affected));
    CHECK(affected.primitives.IsEmpty() && affected.lights.IsEmpty());

    REQUIRE(scene.EditSettings([](WorldSettings& settings) noexcept {
        settings.forceNoPrecomputedLighting = false;
        settings.forceVolumeLightmapsOnly = false;
    }));
    REQUIRE(scene.Count());
    CHECK(scene.HasCount(PartCount, 1));
}

// 정한 수씩 나눠 세고, 다 셀 때까지 앞선 수를 둔다. 세는 동안 온 요청은 끝난 뒤 한 번 더 센다. 세는
// 동안 지운 Actor는 건너뛴다.
TEST(UnbuiltLighting_CountsWithinBudget) {
    UnbuiltScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Count());
    UnbuiltLightingCounter& counter = scene.counter;
    const uint64 sweeps = counter.SweepCount();
    const ObjectHandle block =
        scene.lit.FindComponent(scene.fixture.PartKey(CornellPart::ShortBlock));
    counter.Request();
    scene.Frame(1);
    CHECK(counter.IsCounting() && counter.SweepCount() == sweeps);
    REQUIRE(scene.GetWorld().DestroyActor(scene.GetWorld().GetOwningActor(block)));
    counter.Request();
    CHECK(scene.HasCount(PartCount, 1));
    REQUIRE(scene.Count());
    CHECK(counter.SweepCount() == sweeps + 2);
    CHECK(scene.HasCount(PartCount - 1, 1));
}

} // namespace unbuilt_lighting_tests_file
