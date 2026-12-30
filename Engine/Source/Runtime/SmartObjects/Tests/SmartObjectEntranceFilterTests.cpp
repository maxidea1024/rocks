#include "SmartObjectEntranceTestSupport.h"

#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionSettings.h>
#include <Collision/CollisionTypes.generated.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <SmartObjects/SmartObjectUserComponent.generated.h>
#include <SmartObjects/SmartObjectUserComponent.h>
#include <SmartObjectsTestFixtures/TestAbstractFilter.generated.h>
#include <SmartObjectsTestFixtures/TestAbstractFilter.h>
#include <SmartObjectsTestFixtures/TestWideFilter.generated.h>
#include <SmartObjectsTestFixtures/TestWideFilter.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>

// 입구를 찾는 준비다: filter와 사용자의 크기를 고르기, trace 값, 준비의
// 오류(Docs/Design/SmartObject 5.2·5.4절).
namespace rocks::test {

namespace smart_object_entrance_filter_tests_file {

namespace {

using namespace smart_object_test;
using smart_object_fixture::TestAbstractFilter;
using smart_object_fixture::TestWideFilter;
using Filter = SmartObjectSlotValidationFilter;
using FilterClass = ClassRef<SmartObjectSlotValidationFilter>;

constexpr uint32 NoEntrance = EntranceScene::NoEntrance;
constexpr double Reach = 200.0;
constexpr float Wide = TestWideFilter::WideRadius;
constexpr float Narrow = 20.0f;
constexpr float UserHeight = 180.0f;
const Vec3d PostHalf(20.0, 20.0, 50.0);

SmartObjectUserCapsule Capsule(float radius) noexcept {
    SmartObjectUserCapsule capsule;
    capsule.radius = radius;
    return capsule;
}

NavAgentProperties Agent(float radius) noexcept {
    NavAgentProperties agent;
    agent.radius = radius;
    agent.height = UserHeight;
    return agent;
}

// 입구 하나와, 거기서 50 떨어진 면을 가진 상자가 있는 장면이다. 기본 크기(35)는 지나고
// Wide(60)는 막힌다.
struct TightScene {
    explicit TightScene(bool navigation = false) noexcept : scene(1, navigation) {
        ready = scene.scene.Ready();
        if (ready) {
            scene.Entrance(Vec3d(Reach, 0.0, 0.0));
            ready = scene.Open() && (!navigation || scene.BuildNavMesh()) &&
                    !scene.Block(Vec3d(Reach, 70.0, 100.0), PostHalf).IsNull() && scene.Settle();
        }
    }

    // 요청의 사용자가 입구에 설 수 있는지다.
    bool Fits(const SmartObjectEntranceRequest& request) noexcept {
        const uint32 found = scene.Found(request);
        CHECK(found == 0 || found == NoEntrance);
        return found == 0;
    }

    World& Current() noexcept {
        return *scene.scene.world;
    }

    // 입구를 찾다가 남긴 Error 수다. 충돌과 내비의 기록은 세지 않는다.
    uint32 Errors() noexcept {
        return logs.Count(LogLevel::Error, "Slot ");
    }

    ConditionLogs logs;
    EntranceScene scene;
    bool ready = false;
};

// Wall을 막는 질의 profile과 지나는 질의 profile이다. OverlapAllDynamic은 상자 컴포넌트의 기본이다.
constexpr const char* ProfileLayer = R"({ "Collision": { "profiles": [
    { "name": "OverlapAllDynamic", "collisionEnabled": "QueryOnly", "objectTypeName": "WorldDynamic" },
    { "name": "Wall", "collisionEnabled": "QueryAndPhysics", "objectTypeName": "WorldStatic" },
    { "name": "StopsAtWall", "collisionEnabled": "QueryOnly", "objectTypeName": "Pawn" },
    { "name": "PassesWall", "collisionEnabled": "QueryOnly", "objectTypeName": "Pawn",
      "customResponses": [ { "channel": "WorldStatic", "response": "Ignore" } ] }
  ] } })";

template <class Profile>
void UseTransitionProfile(Filter& filter) noexcept {
    filter.entry.transitionTrace.kind = SmartObjectTraceKind::Profile;
    if (!filter.entry.transitionTrace.profile.TryAssign(Profile::Name)) {
        platform::Fatal("Test trace profile could not be set");
    }
}

struct StopsAtWall {
    static constexpr const char* Name = "StopsAtWall";
};

struct PassesWall {
    static constexpr const char* Name = "PassesWall";
};

void UseAgentSize(Filter& filter) noexcept {
    filter.entry.useNavigationCapsuleSize = true;
}

} // namespace

TEST(SmartObjectEntranceFilter_RequestThenUserThenDefault) {
    TightScene tight;
    REQUIRE(tight.ready);
    World& world = tight.Current();
    auto user = world.SpawnActor<Actor>();
    REQUIRE(user.IsOk());
    SmartObjectEntranceRequest request = CheckingEntrance();
    CHECK(tight.Fits(request));
    request.user = user.Value();
    CHECK(tight.Fits(request));
    auto component = world.AddComponent<SmartObjectUserComponent>(user.Value());
    REQUIRE(component.IsOk());
    // 컴포넌트가 filter를 고르지 않았다.
    CHECK(tight.Fits(request));
    REQUIRE(world.With<SmartObjectUserComponent>(
        component.Value(), [](SmartObjectUserComponent& value) noexcept {
            value.validationFilter = FilterClass::Of<TestWideFilter>();
        }));
    CHECK(!tight.Fits(request));
    request.validationFilter = FilterClass::Of<Filter>();
    CHECK(tight.Fits(request));
    CHECK(tight.Errors() == 0);
}

// filter가 크기를 정하면 요청과 사용자의 크기는 쓰지 않는다.
TEST(SmartObjectEntranceFilter_FixedCapsuleIgnoresTheUser) {
    TightScene tight;
    REQUIRE(tight.ready);
    SmartObjectEntranceRequest request = CheckingEntrance();
    request.userCapsule = Capsule(Wide);
    request.navAgent = Agent(Wide);
    CHECK(tight.Fits(request));
    request.userCapsule = Capsule(Narrow);
    request.validationFilter = FilterClass::Of<TestWideFilter>();
    CHECK(!tight.Fits(request));
}

TEST(SmartObjectEntranceFilter_AgentCapsule) {
    const TestSlotFilter::Scope configured(&UseAgentSize);
    TightScene tight(true);
    REQUIRE(tight.ready);
    World& world = tight.Current();
    SmartObjectEntranceRequest request = Filtered(CheckingEntrance());
    // 사용자를 모르면 filter의 크기다.
    CHECK(tight.Fits(request));
    request.navAgent = Agent(Wide);
    CHECK(!tight.Fits(request));
    // 요청의 크기가 agent보다 먼저다.
    request.userCapsule = Capsule(Narrow);
    CHECK(tight.Fits(request));
    request.navAgent = {};
    request.userCapsule = Capsule(Wide);
    CHECK(!tight.Fits(request));

    // 사용자의 agent다. 크기는 캐릭터의 캡슐에서 온다.
    request.userCapsule = {};
    auto character = world.SpawnActor<Character>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d(0.0, -300.0, 200.0), Vec3d::One())));
    REQUIRE(character.IsOk());
    request.user = character.Value();
    CHECK(tight.Fits(request));
    auto capsule = world.With<Character>(character.Value(), [](Character& value) noexcept {
        return value.CapsuleComponentHandle();
    });
    REQUIRE(capsule.IsOk());
    REQUIRE(world.With<CapsuleComponent>(capsule.Value(), [](CapsuleComponent& value) noexcept {
        return value.SetCapsuleRadius(Wide);
    }));
    CHECK(!tight.Fits(request));
    // 요청의 agent가 사용자의 것보다 먼저다.
    request.navAgent = Agent(Narrow);
    CHECK(tight.Fits(request));
    CHECK(tight.Errors() == 0);
}

// agent의 크기로 볼 때 넘어갈 수 있는 높이는 navmesh 설정의 35다. filter의 50이 아니다.
TEST(SmartObjectEntranceFilter_AgentStepHeight) {
    const TestSlotFilter::Scope configured(&UseAgentSize);
    EntranceScene scene(1, true);
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d(Reach, 0.0, 0.0));
    REQUIRE(scene.Open() && scene.BuildNavMesh());
    // 윗면이 42다.
    REQUIRE(!scene.Block(Vec3d(Reach, 0.0, 22.0), Vec3d(20.0, 20.0, 20.0)).IsNull());
    REQUIRE(scene.Settle());
    SmartObjectEntranceRequest request = Filtered(CheckingEntrance());
    CHECK(scene.Found(request) == 0);
    request.navAgent = Agent(Narrow);
    CHECK(scene.Found(request) == NoEntrance);
}

TEST(SmartObjectEntranceFilter_CapsuleErrors) {
    TightScene tight;
    REQUIRE(tight.ready);
    {
        const TestSlotFilter::Scope configured(
            [](Filter& filter) noexcept { filter.entry.userCapsule.radius = 0.0f; });
        SmartObjectEntranceRequest request = Filtered(CheckingEntrance());
        CHECK(tight.scene.Find(request).Error() == ErrorCode::InvalidArgument);
        CHECK(tight.logs.Count(LogLevel::Error, "no usable user capsule") == 1);
        // 겹침을 보지 않으면 크기도 보지 않는다.
        CHECK(tight.scene.Found(Filtered(Unchecked())) == 0);
        request = Filtered(Unchecked());
        request.checkSlotOverlap = true;
        CHECK(tight.scene.Find(request).Error() == ErrorCode::InvalidArgument);
    }

    const TestSlotFilter::Scope configured(&UseAgentSize);
    SmartObjectEntranceRequest request = Filtered(CheckingEntrance());
    request.navAgent = Agent(Narrow);
    CHECK(tight.scene.Find(request).Error() == ErrorCode::NotReady);
    CHECK(tight.logs.Count(LogLevel::Error, "needs the step height of the user's navmesh") == 1);
    CHECK(tight.Errors() == 3);
}

// 크기를 알 수 없는 사용자다.
TEST(SmartObjectEntranceFilter_UserWithoutASize) {
    const TestSlotFilter::Scope configured(&UseAgentSize);
    TightScene tight(true);
    REQUIRE(tight.ready);
    auto user = tight.Current().SpawnActor<Actor>();
    REQUIRE(user.IsOk());
    SmartObjectEntranceRequest request = Filtered(CheckingEntrance());
    request.user = user.Value();
    CHECK(tight.scene.Find(request).Error() == ErrorCode::InvalidArgument);
    CHECK(tight.logs.Count(LogLevel::Error, "no usable user capsule") == 1);
    CHECK(tight.Errors() == 1);
}

TEST(SmartObjectEntranceFilter_PreparationErrors) {
    TightScene tight;
    REQUIRE(tight.ready);
    World& world = tight.Current();
    SmartObjectEntranceRequest request = Unchecked();
    request.projectNavigation = true;
    CHECK(tight.scene.Find(request).Error() == ErrorCode::NotReady);
    CHECK(tight.logs.Count(LogLevel::Error, "the world has no navmesh for the user") == 1);

    request = Unchecked();
    request.validationFilter = FilterClass::Of<TestAbstractFilter>();
    CHECK(tight.scene.Find(request).Error() == ErrorCode::Unsupported);
    CHECK(tight.logs.Count(LogLevel::Error, "can't be read: Unsupported") == 1);
    // filter가 아닌 클래스와 등록하지 않은 클래스다.
    request.validationFilter = FilterClass(TypeIdOf<Actor>());
    CHECK(tight.scene.Find(request).Error() == ErrorCode::InvalidArgument);
    request.validationFilter = FilterClass(TypeId{1, 2});
    CHECK(tight.scene.Find(request).Error() == ErrorCode::NotFound);
    CHECK(tight.logs.Count(LogLevel::Error, "Slot validation filter class") == 2);
    CHECK(tight.Errors() == 4);

    // 사라진 Actor와 Actor가 아닌 객체다.
    auto user = world.SpawnActor<Actor>();
    REQUIRE(user.IsOk());
    auto component = world.AddComponent<SmartObjectUserComponent>(user.Value());
    REQUIRE(component.IsOk());
    request = Unchecked();
    request.user = component.Value();
    CHECK(tight.scene.Find(request).Error() == ErrorCode::StaleHandle);
    REQUIRE(world.DestroyActor(user.Value()) && tight.scene.Settle());
    request.user = user.Value();
    CHECK(tight.scene.Find(request).Error() == ErrorCode::StaleHandle);
}

TEST(SmartObjectEntranceFilter_SearchExtents) {
    TightScene tight;
    REQUIRE(tight.ready);
    SmartObjectEntranceRequest request = Filtered(Unchecked());
    {
        const TestSlotFilter::Scope configured(
            [](Filter& filter) noexcept { filter.entry.searchExtents.y = -1.0; });
        CHECK(tight.scene.Find(request).Error() == ErrorCode::InvalidArgument);
        CHECK(tight.logs.Count(LogLevel::Error, "unusable search extents") == 1);
    }

    // 상자의 높이가 바닥을 찾는 범위다. 객체를 10 띄웠다.
    const TestSlotFilter::Scope configured(
        [](Filter& filter) noexcept { filter.entry.searchExtents.z = 5.0; });
    request.traceGround = true;
    const Transform raised = At(Vec3d(0.0, 0.0, 10.0));
    Array<SmartObjectEntranceResult> found = tight.scene.Query(request, raised);
    REQUIRE(found.Size() == 1);
    CHECK(!found[0].valid);
    request.validationFilter = {};
    found = tight.scene.Query(request, raised);
    REQUIRE(found.Size() == 1);
    CHECK(found[0].valid);
}

TEST(SmartObjectEntranceFilter_ExitValues) {
    TightScene tight;
    REQUIRE(tight.ready);
    SmartObjectEntranceRequest entry = Filtered(CheckingEntrance());
    SmartObjectEntranceRequest exit = entry;
    exit.locationType = SmartObjectLocationType::Exit;
    {
        // 기본은 나올 때도 들어갈 때의 값이다.
        const TestSlotFilter::Scope configured(
            [](Filter& filter) noexcept { filter.exit.userCapsule.radius = Wide; });
        CHECK(tight.Fits(entry) && tight.Fits(exit));
    }

    const TestSlotFilter::Scope configured([](Filter& filter) noexcept {
        filter.exit.userCapsule.radius = Wide;
        filter.useEntryParamsForExit = false;
    });
    CHECK(tight.Fits(entry) && !tight.Fits(exit));
}

// 바닥은 groundTrace로, 겹침은 transitionTrace로 본다.
TEST(SmartObjectEntranceFilter_ObjectTypes) {
    const TestSlotFilter::Scope configured([](Filter& filter) noexcept {
        filter.entry.groundTrace.kind = SmartObjectTraceKind::ObjectTypes;
        filter.entry.transitionTrace.kind = SmartObjectTraceKind::ObjectTypes;
        if (!filter.entry.groundTrace.objectTypes.TryPushBack(CollisionChannel::WorldStatic) ||
            !filter.entry.transitionTrace.objectTypes.TryPushBack(CollisionChannel::WorldDynamic) ||
            !filter.entry.transitionTrace.objectTypes.TryPushBack(CollisionChannel::Vehicle)) {
            platform::Fatal("Test trace object types could not be set");
        }
    });
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d(Reach, 0.0, 0.0));
    REQUIRE(scene.Open());
    World& world = *scene.scene.world;
    auto post = world.SpawnActor<Actor>();
    REQUIRE(post.IsOk());
    const ObjectHandle box = scene.AddBox(post.Value(), Vec3d(Reach, 0.0, 100.0), PostHalf);
    REQUIRE(!box.IsNull());
    SmartObjectEntranceRequest request = Filtered(CheckingEntrance());
    request.traceGround = true;
    constexpr CollisionChannel Types[] = {CollisionChannel::WorldStatic,
                                          CollisionChannel::WorldDynamic, CollisionChannel::Vehicle,
                                          CollisionChannel::Pawn};
    for (const CollisionChannel type : Types) {
        REQUIRE(world.With<BoxComponent>(
            box, [&](BoxComponent& value) noexcept { return value.SetCollisionObjectType(type); }));
        REQUIRE(scene.Settle());
        const bool blocks =
            type == CollisionChannel::WorldDynamic || type == CollisionChannel::Vehicle;
        CHECK(scene.Found(request) == (blocks ? NoEntrance : 0u));
    }
}

// 상자가 응답하지 않는 채널로 보면 막히지 않는다.
TEST(SmartObjectEntranceFilter_TraceChannel) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d(Reach, 0.0, 0.0));
    REQUIRE(scene.Open());
    World& world = *scene.scene.world;
    auto post = world.SpawnActor<Actor>();
    REQUIRE(post.IsOk());
    const ObjectHandle box = scene.AddBox(post.Value(), Vec3d(Reach, 0.0, 100.0), PostHalf);
    REQUIRE(world.With<BoxComponent>(box, [](BoxComponent& value) noexcept {
        return value.SetCollisionResponseToChannel(CollisionChannel::Camera,
                                                   CollisionResponse::Ignore);
    }));
    REQUIRE(scene.Settle());
    CHECK(scene.Found(CheckingEntrance()) == NoEntrance);
    const TestSlotFilter::Scope configured([](Filter& filter) noexcept {
        filter.entry.transitionTrace.traceChannel = CollisionChannel::Camera;
    });
    CHECK(scene.Found(Filtered(CheckingEntrance())) == 0);
}

// profile의 응답이 막는 것을 정한다.
TEST(SmartObjectEntranceFilter_TraceProfile) {
    rocks::test::config::ConfigFixture settings;
    rocks::config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterCollisionTypes(settings.registration).IsOk());
    REQUIRE(context.RegisterSettings<CollisionSettings>().IsOk());
    REQUIRE(context
                .AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5", "Engine",
                              "<engine>", StringView(ProfileLayer))
                .IsOk());
    REQUIRE(context.Sync().IsOk());
    ConditionLogs logs;
    EntranceScene scene(1, false, &context);
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d(Reach, 0.0, 0.0));
    REQUIRE(scene.Open());
    World& world = *scene.scene.world;
    auto post = world.SpawnActor<Actor>();
    REQUIRE(post.IsOk());
    const ObjectHandle box = scene.AddBox(post.Value(), Vec3d(Reach, 0.0, 100.0), PostHalf);
    REQUIRE(!box.IsNull());
    REQUIRE(world.With<BoxComponent>(box, [](BoxComponent& value) noexcept {
        return value.SetCollisionProfileName(StringView("Wall"));
    }));
    REQUIRE(scene.Settle());
    {
        const TestSlotFilter::Scope configured(&UseTransitionProfile<StopsAtWall>);
        CHECK(scene.Found(Filtered(CheckingEntrance())) == NoEntrance);
    }

    const TestSlotFilter::Scope configured(&UseTransitionProfile<PassesWall>);
    CHECK(scene.Found(Filtered(CheckingEntrance())) == 0);
    CHECK(logs.Count(LogLevel::Error, "Slot ") == 0);
}

// 테이블에 없는 profile은 알리고 막힌 것으로 본다. 쓰지 않는 trace는 보지 않는다.
TEST(SmartObjectEntranceFilter_UnknownProfile) {
    const TestSlotFilter::Scope configured([](Filter& filter) noexcept {
        for (SmartObjectTraceParams* const trace :
             {&filter.entry.groundTrace, &filter.entry.transitionTrace}) {
            trace->kind = SmartObjectTraceKind::Profile;
            if (!trace->profile.TryAssign("NoSuchProfile")) {
                platform::Fatal("Test trace profile could not be set");
            }
        }
    });
    TightScene tight;
    REQUIRE(tight.ready);
    CHECK(tight.scene.Found(Filtered(Unchecked())) == 0);
    CHECK(tight.Errors() == 0);
    SmartObjectEntranceRequest request = Filtered(Unchecked());
    request.traceGround = true;
    CHECK(tight.scene.Found(request) == NoEntrance);
    CHECK(tight.Errors() == 1);
    CHECK(tight.scene.Found(Filtered(CheckingEntrance())) == NoEntrance);
    CHECK(tight.logs.Count(LogLevel::Error, "NoSuchProfile is not in the collision profile") == 2);
    CHECK(tight.Errors() == 2);
}

TEST(SmartObjectEntranceFilter_NavigationFilter) {
    EntranceScene scene(1, true);
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d(Reach, 0.0, 0.0));
    REQUIRE(scene.Open() && scene.BuildNavMesh());
    SmartObjectEntranceRequest request = Filtered(Unchecked());
    request.projectNavigation = true;
    {
        // 아무 다각형도 지나지 못하는 filter지만 쓰지 않는다.
        const TestSlotFilter::Scope configured(
            [](Filter& filter) noexcept { filter.entry.navigationFilter.includeFlags = 0; });
        CHECK(scene.Found(request) == 0);
    }

    const TestSlotFilter::Scope configured([](Filter& filter) noexcept {
        filter.entry.navigationFilter.includeFlags = 0;
        filter.entry.useNavigationFilter = true;
    });
    CHECK(scene.Found(request) == NoEntrance);
}

} // namespace smart_object_entrance_filter_tests_file

} // namespace rocks::test
