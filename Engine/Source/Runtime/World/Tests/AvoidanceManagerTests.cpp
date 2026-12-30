// RVO 회피 관리자 시험이다(Docs/Design/AiRuntime 10.7절·10.12절 — UE UAvoidanceManager): id 풀·
// 등록·수명 절반 주기 정리·해제·max weight 보존·자동 정리 끄기와, 회피 속도의 손계산 golden(정지
// 상대 VO −40°, 다가오는 상대 RVO −23°, max weight 상대 VO −55°, 오른쪽 둘째 상대 +40°, 경계 선분이
// 막은 방향 건너뛰기)·거르기(멀어짐·그룹·높이·시험 반경)·꺼짐.
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Navigation/AvoidanceManager.h>
#include <World/Navigation/INavEdgeProvider.generated.h>
#include <World/Navigation/IRvoAvoidance.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/AvoidanceAgentFixture.generated.h>
#include <WorldTestFixtures/AvoidanceAgentFixture.h>
#include <WorldTestFixtures/EdgeProviderFixture.generated.h>
#include <WorldTestFixtures/EdgeProviderFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::test::avoidance_manager_tests_file {

namespace {

constexpr double TickSeconds = 1.0 / 60.0;
constexpr double GoldenTolerance = 1.0e-3;
// 수명 절반(0.75초 = 45 Tick)을 넘기는 Tick 수다.
constexpr int HalfLifeTicks = 46;
// 시험 캐릭터 크기·속도다(cm, cm/s).
constexpr float AgentRadius = 34.0f;
constexpr float AgentHalfHeight = 88.0f;
constexpr double AgentSpeed = 100.0;
constexpr float TestRadius = 500.0f;
constexpr double PredictSeconds = 0.5;
// 앞(x 200)의 상대와 오른쪽 아래(200, −160)의 둘째 상대다.
const Vec3d AheadCenter(200.0, 0.0, 0.0);
const Vec3d RightCenter(200.0, -160.0, 0.0);
constexpr int32 AheadUid = 10;
constexpr int32 RightUid = 11;
// 아주 가까이 앞서 멀어지는 상대와 그 잘린 회피 속도(손계산 — 10.13절)다.
constexpr int32 CloseUid = 12;
const Vec3d CloseCenter(5.0, 0.0, 0.0);
const Vec3d CloseVelocity(2.0, 0.0, 0.0);
const Vec3d ClippedVelocity(4.548516, -51.989766, 0.0);

struct AvoidanceWorld {
    AvoidanceWorld() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        subsystemTypes[0] = AvoidanceManager::Type();
        WorldDesc desc;
        desc.name = "Avoidance";
        desc.context = {0x41564f49ull, 1};
        desc.timeStep = {TickSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes);
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
            registered = registered && world->Initialize().IsOk() && world->BeginPlay().IsOk();
        }
    }

    ~AvoidanceWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    AvoidanceManager& Manager() noexcept {
        return *world->GetSubsystem<AvoidanceManager>();
    }

    bool Ticks(int count) noexcept {
        for (int i = 0; i < count; ++i) {
            if (!world->Tick(TickSeconds).IsOk()) {
                return false;
            }
        }

        return true;
    }

    template <class T>
    ObjectHandle AddComponent() noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<T>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    WorldSubsystemType subsystemTypes[1];
    UniquePtr<World> world;
};

bool NearVec(const Vec3d& value, const Vec3d& expected) noexcept {
    return math::Abs(value.x - expected.x) <= GoldenTolerance &&
           math::Abs(value.y - expected.y) <= GoldenTolerance &&
           math::Abs(value.z - expected.z) <= GoldenTolerance;
}

// 각도(도) 방향의 AgentSpeed 속도다.
Vec3d Heading(double degrees) noexcept {
    const double radians = math::DegreesToRadians(degrees);
    return Vec3d(math::Cos(radians), math::Sin(radians), 0.0) * AgentSpeed;
}

NavAvoidanceData Agent(const AvoidanceManager& manager, const Vec3d& center, const Vec3d& velocity,
                       float weight = 0.5f) noexcept {
    return manager.MakeAvoidanceData(center, AgentRadius, AgentHalfHeight, velocity, weight, 1u,
                                     NavAvoidanceBits(NavAvoidanceAllGroups), 0u, TestRadius);
}

} // namespace

// id 풀·등록·정리(Docs/Design/AiRuntime 10.7절 — UE GetNewAvoidanceUID·RegisterMovementComponent·
// RemoveOutdatedObjects·RemoveAvoidanceObject·UpdateRVO_Internal·OverrideToMaxWeight).
TEST(Avoidance_ManagerIds) {
    AvoidanceWorld fixture;
    REQUIRE(fixture.registered);
    AvoidanceManager& manager = fixture.Manager();
    CHECK(manager.Settings().defaultTimeToLive == AvoidanceSettings::DefaultTimeToLive);
    CHECK(manager.Settings().deltaTimeToPredict == AvoidanceSettings::DefaultDeltaTimeToPredict);
    CHECK(manager.IsAutoPurgeEnabled());
    CHECK(manager.IsSystemActive());
    CHECK(manager.NewAvoidanceUid() == 0);

    const ObjectHandle first = fixture.AddComponent<world_fixture::AvoidanceAgentFixture>();
    const ObjectHandle second = fixture.AddComponent<world_fixture::AvoidanceAgentFixture>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    CHECK(fixture.world->With<world_fixture::AvoidanceAgentFixture>(
        first, [](world_fixture::AvoidanceAgentFixture& agent) noexcept {
            agent.origin = Vec3d(10.0, 20.0, 30.0);
            agent.velocity = Vec3d(100.0, 0.0, 50.0);
        }));
    CHECK(manager.RegisterMovementComponent(first, 0.25f));
    CHECK(manager.RegisterMovementComponent(second, 0.5f));
    // interface가 아니면 거짓이다.
    auto plain = fixture.world->SpawnActor<Actor>();
    REQUIRE(plain);
    CHECK(!manager.RegisterMovementComponent(plain.Value(), 0.5f));
    CHECK(fixture.world->With<world_fixture::AvoidanceAgentFixture>(
        first, [](world_fixture::AvoidanceAgentFixture& agent) noexcept {
            CHECK(agent.uid == 0);
            CHECK(agent.weight == 0.25f);
        }));
    CHECK(fixture.world->With<world_fixture::AvoidanceAgentFixture>(
        second,
        [](world_fixture::AvoidanceAgentFixture& agent) noexcept { CHECK(agent.uid == 1); }));
    CHECK(manager.ObjectCount() == 2u);
    const NavAvoidanceData* data = manager.AvoidanceObject(0);
    REQUIRE(data != nullptr);
    CHECK(NearVec(data->center, Vec3d(10.0, 20.0, 30.0)));
    CHECK(NearVec(data->velocity, Vec3d(100.0, 0.0, 0.0)));
    CHECK(data->radius == AgentRadius * AvoidanceSettings::DefaultArtificialRadiusExpansion);
    CHECK(data->weight == 0.25f);
    CHECK(data->remainingTimeToLive == AvoidanceSettings::DefaultTimeToLive);

    // max weight 시각은 자료 갱신에도 남는다.
    manager.OverrideToMaxWeight(0, 2.0);
    const double overrideTime = manager.AvoidanceObject(0)->overrideWeightTime;
    CHECK(overrideTime == fixture.world->Clock().GameTimeSeconds() + 2.0);
    manager.UpdateRvo(first);
    CHECK(manager.AvoidanceObject(0)->overrideWeightTime == overrideTime);

    // 수명 절반마다 줄고 두 번째에 만료돼 풀로 간다(넣은 차례 — 풀 끝부터 다시 쓴다).
    REQUIRE(fixture.Ticks(HalfLifeTicks));
    CHECK(manager.AvoidanceObject(0)->remainingTimeToLive ==
          AvoidanceSettings::DefaultTimeToLive * 0.5f);
    REQUIRE(fixture.Ticks(HalfLifeTicks));
    CHECK(manager.AvoidanceObject(0)->ShouldBeIgnored());
    CHECK(manager.AvoidanceObject(1)->ShouldBeIgnored());
    CHECK(manager.ObjectCount() == 2u);
    CHECK(manager.NewAvoidanceUid() == 1);
    CHECK(manager.NewAvoidanceUid() == 0);
    CHECK(manager.NewAvoidanceUid() == 2);

    // 해제는 만료시키고 풀에 한 번만 넣는다(음수는 무동작).
    manager.UpdateRvo(5, Agent(manager, Vec3d(), Vec3d()));
    manager.RemoveAvoidanceObject(-1);
    manager.RemoveAvoidanceObject(5);
    manager.RemoveAvoidanceObject(5);
    CHECK(manager.AvoidanceObject(5)->ShouldBeIgnored());
    CHECK(manager.NewAvoidanceUid() == 5);
    CHECK(manager.NewAvoidanceUid() == 3);

    // 자동 정리를 끄면 수명이 줄지 않는다.
    manager.SetAutoPurgeOutdatedObjects(false);
    CHECK(manager.RegisterMovementComponent(first, 0.5f));
    REQUIRE(fixture.Ticks(HalfLifeTicks * 3));
    CHECK(manager.AvoidanceObject(3)->remainingTimeToLive == AvoidanceSettings::DefaultTimeToLive);
}

// 회피 속도(UE GetAvoidanceVelocity_Internal): 손계산 golden과 거르기·꺼짐.
TEST(Avoidance_VelocityCones) {
    AvoidanceWorld fixture;
    REQUIRE(fixture.registered);
    AvoidanceManager& manager = fixture.Manager();
    const NavAvoidanceData self = Agent(manager, Vec3d(), Heading(0.0));
    // 막는 것이 없으면 그대로다.
    CHECK(NearVec(manager.AvoidanceVelocity(self, PredictSeconds), self.velocity));

    // 정지 상대(VO): 원뿔 반각 27°라 ±23°는 막히고 오른쪽 −40°가 먼저 고른 최선이다.
    manager.UpdateRvo(AheadUid, Agent(manager, AheadCenter, Vec3d()));
    CHECK(NearVec(manager.AvoidanceVelocity(self, PredictSeconds), Heading(-40.0)));
    // 자기 id는 뺀다.
    CHECK(NearVec(manager.AvoidanceVelocityIgnoringUid(self, PredictSeconds, AheadUid),
                  self.velocity));

    // 다가오는 상대(RVO, 상대 무게 0): 원뿔 꼭짓점이 (25, 0)으로 옮겨 −23°가 빈다.
    manager.UpdateRvo(AheadUid, Agent(manager, AheadCenter, Heading(180.0), 0.0f));
    CHECK(NearVec(manager.AvoidanceVelocity(self, PredictSeconds), Heading(-23.0)));
    // max weight 상대는 VO다: 꼭짓점 (−50, 0)이라 −55°까지 막힌다.
    manager.OverrideToMaxWeight(AheadUid, 5.0);
    CHECK(NearVec(manager.AvoidanceVelocity(self, PredictSeconds), Heading(-55.0)));
    manager.UpdateRvo(AheadUid, Agent(manager, AheadCenter, Vec3d()));
    manager.OverrideToMaxWeight(AheadUid, 0.0);

    // 멀어지는 쪽이면 무시한다.
    const NavAvoidanceData away = Agent(manager, Vec3d(), Heading(180.0));
    CHECK(NearVec(manager.AvoidanceVelocity(away, PredictSeconds), away.velocity));
    // 그룹 무시·피할 그룹 밖이면 그대로다.
    NavAvoidanceData ignoring = self;
    ignoring.groupsToIgnore = 1u;
    CHECK(NearVec(manager.AvoidanceVelocity(ignoring, PredictSeconds), self.velocity));
    NavAvoidanceData otherGroups = self;
    otherGroups.groupsToAvoid = 2u;
    CHECK(NearVec(manager.AvoidanceVelocity(otherGroups, PredictSeconds), self.velocity));
    // 높이 차가 두 halfHeight + 여유를 넘으면 무시한다.
    const double highZ = 2.0 * AgentHalfHeight + AvoidanceSettings::DefaultHeightCheckMargin + 1.0;
    NavAvoidanceData high = self;
    high.center.z = highZ;
    CHECK(NearVec(manager.AvoidanceVelocity(high, PredictSeconds), self.velocity));
    high.center.z = highZ - 2.0;
    CHECK(NearVec(manager.AvoidanceVelocity(high, PredictSeconds), Heading(-40.0)));
    // 시험 반경 밖이면 무시한다.
    NavAvoidanceData near = self;
    near.testRadius2D = 150.0f;
    CHECK(NearVec(manager.AvoidanceVelocity(near, PredictSeconds), self.velocity));

    // 오른쪽 둘째 상대가 −40°를 막으면 여러 원뿔을 재귀로 거쳐 왼쪽 +40°다.
    manager.UpdateRvo(RightUid, Agent(manager, RightCenter, Vec3d()));
    CHECK(NearVec(manager.AvoidanceVelocity(self, PredictSeconds), Heading(40.0)));
    manager.RemoveAvoidanceObject(RightUid);
    CHECK(NearVec(manager.AvoidanceVelocity(self, PredictSeconds), Heading(-40.0)));

    // 경계 선분이 −40° 방향을 가로지르면 건너뛰어 +40°다(막혔을 때만 묻는다).
    const ObjectHandle provider = fixture.AddComponent<world_fixture::EdgeProviderFixture>();
    REQUIRE(!provider.IsNull());
    CHECK(fixture.world->With<world_fixture::EdgeProviderFixture>(
        provider, [](world_fixture::EdgeProviderFixture& edges) noexcept {
            CHECK(edges.edges.TryPushBack(
                NavEdgeSegment{Vec3d(30.0, -40.0, 0.0), Vec3d(30.0, 0.0, 0.0)}));
        }));
    manager.SetNavEdgeProvider(provider);
    CHECK(NearVec(manager.AvoidanceVelocity(self, PredictSeconds), Heading(40.0)));
    CHECK(NearVec(manager.AvoidanceVelocity(away, PredictSeconds), away.velocity));
    auto asks = fixture.world->With<world_fixture::EdgeProviderFixture>(
        provider, [](world_fixture::EdgeProviderFixture& edges) noexcept { return edges.asks; });
    REQUIRE(asks);
    CHECK(asks.Value() == 1u);
    manager.SetNavEdgeProvider({});

    // 여덟 방향이 모두 원뿔 안이면 base 쪽으로 잘린 점이 답이다(AvoidCones 가중): (5, 0)에서
    // (2, 0)으로 멀어지는 상대(VO, 꼭짓점 (1, 0), 반각 87.2°)는 base를 원뿔 밖에 두고 모든 후보를
    // 덮는다. 점수 w³·cosθ가 가장 큰 −85°가 오른쪽 평면에서 0.5219배로 잘린다(손계산).
    manager.RemoveAvoidanceObject(AheadUid);
    manager.UpdateRvo(CloseUid, Agent(manager, CloseCenter, CloseVelocity));
    CHECK(NearVec(manager.AvoidanceVelocity(self, PredictSeconds), ClippedVelocity));
    manager.RemoveAvoidanceObject(CloseUid);
    manager.UpdateRvo(AheadUid, Agent(manager, AheadCenter, Vec3d()));

    // 꺼짐·시간 0 이하는 그대로다.
    manager.SetSystemActive(false);
    CHECK(NearVec(manager.AvoidanceVelocity(self, PredictSeconds), self.velocity));
    manager.SetSystemActive(true);
    CHECK(NearVec(manager.AvoidanceVelocity(self, 0.0), self.velocity));
    CHECK(NearVec(manager.AvoidanceVelocity(self, PredictSeconds), Heading(-40.0)));
}

} // namespace rocks::test::avoidance_manager_tests_file
