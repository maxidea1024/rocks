#include "../Private/Extract/ExtractGameLane.h"
#include "ExtractBothWays.h"
#include "IgnisExtractFixture.h"
#include "IgnisSplineMeshFixture.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>

// 뒤 스레드에서 하는 추출의 시험이다(Docs/Design/Ignis 14.20.10절 IG-V6a). 결과가 바로 한 추출과
// 같은지는 추출 시험들이 ExtractBothWays로 장면마다 본다. 여기서는 도중에 닫기, 그 사이에 연
// 패키지, 파일을 읽는 스레드를 본다.
namespace rocks::ignis_extract_test {

using bake_extract::ExtractGameLane;

namespace {

namespace bake_extract_lane_tests {

// 저장해 닫아 둔 메시를 쓰는 Cornell box다. 추출이 메시 패키지를 연다.
struct SavedScene {
    SavedScene() noexcept : root("ignis-lane"), fixture(&root) {
        ready = root.made && fixture.ready && lock.Acquire(fixture.project.layout, 0).IsOk() &&
                fixture.Build() && fixture.set.Save(fixture.mesh, lock, EditorSaveOptions{}) &&
                fixture.set.Close(fixture.mesh) && fixture.set.Find(fixture.mesh) == nullptr;
    }

    TempProject root;
    Fixture fixture;
    AssetDatabaseLock lock;
    bool ready = false;
};

// 저장하는 Level에 Static 점광원을 놓는다. 실패하면 null이다.
ObjectHandle SpawnStaticLight(Fixture& fixture) noexcept {
    World& world = fixture.GetWorld();
    auto actor = world.SpawnActor<PointLight>(SpawnParams::At(Transform(), fixture.scene.level));
    ObjectHandle light{};
    if (actor) {
        (void)world.With<Actor>(actor.Value(),
                                [&](Actor& value) noexcept { light = value.RootComponent(); });
    }

    const auto fixed = world.With<LightComponent>(light, [](LightComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Static);
    });
    return fixed && world.Settle() ? actor.Value() : ObjectHandle{};
}

// component의 Actor다. 시작까지 마친다. 실패하면 null이다.
ObjectHandle SettledOwner(World& world, ObjectHandle component) noexcept {
    const auto owner = world.With<Component>(
        component, [](Component& value) noexcept { return value.GetOwner(); });
    return owner && world.Settle() ? owner.Value() : ObjectHandle{};
}

// 휘는 메시를 놓는다. 라이트맵을 받고, 메시를 연 뒤에 컴포넌트에서 곡선을 다시 읽는다.
ObjectHandle SpawnBentMesh(Fixture& fixture) noexcept {
    return SettledOwner(fixture.GetWorld(),
                        SpawnSplineMesh(fixture, fixture.scene, RampSpline(), 1));
}

// 인스턴스 메시를 놓는다. 아직 굽지 않는다는 진단이 그 물체를 가리킨다.
ObjectHandle SpawnInstances(Fixture& fixture) noexcept {
    const Transform instances[] = {Transform()};
    return SettledOwner(fixture.GetWorld(),
                        fixture.SpawnIsm(fixture.scene.level, Vec3d::Zero(), instances));
}

// 물체를 항목마다 그 앞에서 없앤 추출들이다.
struct VanishCounts {
    // NotReady로 끝났다.
    uint32 torn = 0;
    // 사라지기 전과 뒤의 장면을 냈다.
    uint32 before = 0;
    uint32 after = 0;
};

// spawn(fixture)이 놓은 Actor를 추출의 항목마다 그 앞에서 없애 본다. 끝까지 한 추출은 그 Actor의
// 진단과 광원과 메시가 모두 있거나 모두 없어야 한다.
template <class Spawn>
VanishCounts VanishBeforeEachItem(const Spawn& spawn) noexcept {
    VanishCounts counts;
    SavedScene scene;
    CHECK(scene.ready);
    Fixture& fixture = scene.fixture;
    World& world = fixture.GetWorld();
    BakeExtractOptions options = fixture.Options();
    options.evaluateSurfaces = false;
    const auto matches = [](const BakeExtractResult& left,
                            const BakeExtractResult& right) noexcept {
        return left.scene.lights.Size() == right.scene.lights.Size() &&
               left.scene.instances.Size() == right.scene.instances.Size() &&
               left.bakedObjects.Size() == right.bakedObjects.Size() &&
               left.diagnostics.Size() == right.diagnostics.Size();
    };
    BakeExtractResult without;
    BakeExtractResult with;
    CHECK(ExtractBakeScene(world, options, without).IsOk());
    bool isDone = false;
    for (usize vanishAt = 0; scene.ready && !isDone; ++vanishAt) {
        const ObjectHandle actor = spawn(fixture);
        const auto vanish = [&]() noexcept {
            return world.DestroyActor(actor).IsOk() && world.Settle().IsOk();
        };
        if (vanishAt == 0) {
            CHECK(ExtractBakeScene(world, options, with).IsOk());
            CHECK(!matches(with, without));
        }

        BakeExtractResult result;
        isDone = true;
        const auto extracted = ExtractInBackground(
            world, options, result,
            BeforeExtractItem::CreateLambda([&](usize item, ExtractGameLane&) noexcept {
                if (item == vanishAt) {
                    isDone = false;
                    CHECK(vanish());
                }
            }));
        if (!extracted) {
            ++counts.torn;
            CHECK(extracted.Error() == ErrorCode::NotReady);
        } else if (matches(result, without)) {
            ++counts.after;
        } else {
            ++counts.before;
            CHECK(matches(result, with));
        }

        CHECK((!isDone || vanish()));
    }

    return counts;
}

} // namespace bake_extract_lane_tests

} // namespace

using namespace bake_extract_lane_tests;

// 어느 항목 앞에서 닫아도 Cancelled로 끝나고, 연 패키지가 남지 않고, 다음 추출에 흔적이 없다.
TEST(BakeExtractLane_CloseBeforeAnyItem) {
    SavedScene scene;
    REQUIRE(scene.ready);
    Fixture& fixture = scene.fixture;
    World& world = fixture.GetWorld();
    const usize open = fixture.set.Count();
    const BakeExtractOptions options = fixture.Options();
    BakeExtractResult whole;
    usize items = 0;
    REQUIRE(ExtractInBackground(
        world, options, whole,
        BeforeExtractItem::CreateLambda([&](usize, ExtractGameLane&) noexcept { ++items; })));
    CHECK(whole.status == BakeExtractStatus::Ok);
    REQUIRE(items > 0);
    for (usize closeAt = 0; closeAt < items; ++closeAt) {
        BakeExtractResult result;
        const auto extracted = ExtractInBackground(
            world, options, result,
            BeforeExtractItem::CreateLambda([closeAt](usize item, ExtractGameLane& lane) noexcept {
                if (item == closeAt) {
                    lane.Close();
                }
            }));
        CHECK(!extracted && extracted.Error() == ErrorCode::Cancelled);
        CHECK(result.scene.instances.IsEmpty() && result.diagnostics.IsEmpty());
        CHECK(fixture.set.Count() == open);
    }

    BakeExtractResult again;
    REQUIRE(ExtractInBackground(world, options, again));
    CHECK(SameExtraction(whole, again));
}

// 항목 사이에 사용자가 연 패키지는 추출이 닫지 않는다.
TEST(BakeExtractLane_KeepsPackagesOpenedBetweenItems) {
    SavedScene scene;
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.fixture.set;
    const AssetId mesh = scene.fixture.mesh;
    BakeExtractResult result;
    REQUIRE(ExtractInBackground(
        scene.fixture.GetWorld(), scene.fixture.Options(), result,
        BeforeExtractItem::CreateLambda([&](usize item, ExtractGameLane&) noexcept {
            CHECK((set.Find(mesh) != nullptr) == (item > 1));
            if (item == 1) {
                CHECK(set.Open(mesh).IsOk());
            }
        })));
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(set.Find(mesh) != nullptr);
}

// 목록에 적은 물체가 항목 사이에 사라지면 그 물체만 빼지 않고 NotReady다. 언제 사라지든 끝까지 한
// 것은 사라지기 전이나 뒤의 장면이다.
TEST(BakeExtractLane_ObjectsVanishBetweenItems) {
    const VanishCounts light = VanishBeforeEachItem(&SpawnStaticLight);
    CHECK((light.torn > 0 && light.before > 1 && light.after > 0));
    // 컴포넌트를 읽을 때, 곡선을 읽을 때, 물체의 참조를 만들 때다.
    const VanishCounts bent = VanishBeforeEachItem(&SpawnBentMesh);
    CHECK((bent.torn > light.torn && bent.after > 0));
    const VanishCounts instances = VanishBeforeEachItem(&SpawnInstances);
    CHECK((instances.torn > light.torn && instances.after > 0));
}

// 게임 스레드는 패키지를 열 때만 파일을 읽는다. 메시의 원본은 추출 스레드가 읽는다.
TEST(BakeExtractLane_ReadsBulksOffTheGameThread) {
    SavedScene scene;
    REQUIRE(scene.ready);
    Fixture& fixture = scene.fixture;
    const uint64 game = platform::CurrentThreadId();
    platform::Atomic<uint32> onGame{0};
    platform::Atomic<uint32> elsewhere{0};
    fixture.project.files.beforeOpen = Delegate<void()>::CreateLambda([&]() noexcept {
        (void)(platform::CurrentThreadId() == game ? onGame : elsewhere)
            .FetchAdd<platform::MemoryOrder::Relaxed>(1);
    });

    // 패키지를 한 번 여는 데 드는 수다.
    REQUIRE(fixture.set.Open(fixture.mesh));
    REQUIRE(fixture.set.Close(fixture.mesh).IsOk());
    const uint32 perOpen = onGame.Load<platform::MemoryOrder::Relaxed>();
    REQUIRE(perOpen > 0);

    BakeExtractResult result;
    REQUIRE(ExtractInBackground(fixture.GetWorld(), fixture.Options(), result));
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(onGame.Load<platform::MemoryOrder::Relaxed>() == perOpen * 2);
    CHECK(elsewhere.Load<platform::MemoryOrder::Relaxed>() > 0);
}

} // namespace rocks::ignis_extract_test
