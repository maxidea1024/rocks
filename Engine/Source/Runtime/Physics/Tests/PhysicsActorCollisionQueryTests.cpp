// ActorCollisionQuery를 진짜 물리 장면으로 시험한다(Docs/Design/ControlRig 17.2절).
#include "PhysicsBodyFixture.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <World/Physics/ActorCollisionQuery.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/WorldCollision.h>

using namespace rocks;
namespace physics_actor_collision_query_tests_file {

using namespace physics_test_support;

namespace {

constexpr double BoxHalf = 50.0;
constexpr double PawnHeight = 300.0;
constexpr double TraceTop = 1000.0;
constexpr double ProbeRadius = 10.0;
constexpr double Tolerance = 0.05;
constexpr double NormalTolerance = 1.0e-3;

// Walker는 WorldDynamic을 못 본 체하는 Pawn이다.
constexpr const char* ProfileLayer = R"({ "Collision": { "profiles": [
    { "name": "Walker", "collisionEnabled": "QueryAndPhysics", "objectTypeName": "Pawn",
      "customResponses": [ { "channel": "WorldDynamic", "response": "Ignore" } ] } ],
  "profileRedirects": [ { "oldName": "OldWalker", "newName": "Walker" } ] } })";

bool NearVector(const Vec3d& value, const Vec3d& expected, double tolerance = Tolerance) noexcept {
    return (value - expected).Length() <= tolerance;
}

// 경고의 수다.
class WarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        count += event.level >= LogLevel::Warning ? 1u : 0u;
        return Result<void>::Success();
    }

    uint32 count = 0;
};

// 위에서 아래로 내려 보내는 물음이다.
CollisionTrace Down(double x = 0.0) noexcept {
    CollisionTrace trace;
    trace.start = Vec3d(x, 0.0, TraceTop);
    trace.end = Vec3d(x, 0.0, -TraceTop);
    trace.traceComplex = false;
    return trace;
}

// 바닥(WorldStatic, 윗면 z = 0) 위의 PawnHeight에 상자(Pawn, 반폭 BoxHalf)가 떠 있다.
struct QueryScene {
    explicit QueryScene(bool withPhysics = true) noexcept
        : bodies(withPhysics, WorldKind::Game, nullptr, ProfileLayer) {
        isReady = bodies.registered && bodies.world && bodies.world->Initialize() &&
                  bodies.world->BeginPlay();
        floor = Add(Vec3d(0.0, 0.0, -BoxHalf), CollisionChannel::WorldStatic);
        pawn = Add(Vec3d(0.0, 0.0, PawnHeight), CollisionChannel::Pawn);
        isReady = isReady && !floor.IsNull() && !pawn.IsNull();
    }

    ObjectHandle Add(const Vec3d& place, CollisionChannel type) noexcept {
        return bodies.SpawnShape<BoxComponent>([&](BoxComponent& box) noexcept {
            box.SetMobility(ComponentMobility::Movable);
            CHECK(box.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf)));
            CHECK(box.SetRelativeLocation(place));
            CHECK(box.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
            CHECK(box.SetCollisionObjectType(type));
            CHECK(box.SetCollisionResponseToAllChannels(CollisionResponse::Block));
        });
    }

    void Respond(ObjectHandle component, CollisionChannel channel,
                 CollisionResponse response) noexcept {
        CHECK(bodies.world->With<PrimitiveComponent>(
            component, [&](PrimitiveComponent& primitive) noexcept {
                return primitive.SetCollisionResponseToChannel(channel, response);
            }));
    }

    ObjectHandle Owner(ObjectHandle component) noexcept {
        const auto owner = bodies.world->With<Component>(
            component, [](const Component& value) noexcept { return value.GetOwner(); });
        return owner ? owner.Value() : ObjectHandle{};
    }

    CollisionTraceResult Trace(const CollisionTrace& trace, ObjectHandle actor = {}) noexcept {
        hit = Untouched;
        return ActorCollisionQuery(*bodies.world, actor).Trace(trace, hit);
    }

    // 답이 닿음이고 닿은 점의 높이가 z인지다.
    bool Hits(const CollisionTrace& trace, double z, ObjectHandle actor = {}) noexcept {
        return Trace(trace, actor) == CollisionTraceResult::Hit &&
               Near(hit.position.z, z, Tolerance);
    }

    // 답이 result이고 hit를 건드리지 않았는지다.
    bool Misses(const CollisionTrace& trace, CollisionTraceResult result,
                ObjectHandle actor = {}) noexcept {
        return Trace(trace, actor) == result && hit.position == Untouched.position &&
               hit.normal == Untouched.normal && hit.center == Untouched.center;
    }

    static constexpr double PawnTop = PawnHeight + BoxHalf;
    static constexpr CollisionTraceHit Untouched{Vec3d(1.0, 2.0, 3.0), Vec3d(4.0, 5.0, 6.0),
                                                 Vec3d(7.0, 8.0, 9.0)};

    BodyWorldFixture bodies;
    bool isReady = false;
    ObjectHandle floor;
    ObjectHandle pawn;
    CollisionTraceHit hit;
};

} // namespace

TEST(PhysicsActorCollisionQuery_LinesAndSpheres) {
    QueryScene scene;
    REQUIRE(scene.isReady);
    const Vec3d up(0.0, 0.0, 1.0);
    // 0 이하의 반지름은 선이다.
    for (const double radius : {0.0, -5.0}) {
        CollisionTrace line = Down();
        line.radius = radius;
        CHECK(scene.Hits(line, QueryScene::PawnTop));
        CHECK(NearVector(scene.hit.normal, up, NormalTolerance));
        CHECK(NearVector(scene.hit.center, scene.hit.position));
    }

    CollisionTrace sphere = Down();
    sphere.radius = ProbeRadius;
    CHECK(scene.Hits(sphere, QueryScene::PawnTop));
    CHECK(NearVector(scene.hit.normal, up, NormalTolerance));
    CHECK(NearVector(scene.hit.center, Vec3d(0.0, 0.0, QueryScene::PawnTop + ProbeRadius)));

    // 상자의 옆을 선은 지나가고 구는 스친다. 모서리에 닿아도 방향은 면의 것이다.
    CollisionTrace beside = Down(BoxHalf + ProbeRadius * 0.5);
    CHECK(scene.Misses(beside, CollisionTraceResult::Clear));
    beside.radius = ProbeRadius;
    CHECK(scene.Trace(beside) == CollisionTraceResult::Hit);
    CHECK(Near(scene.hit.position.x, BoxHalf, Tolerance));
    CHECK(NearVector(scene.hit.normal, up, NormalTolerance));
    CHECK(Near(scene.hit.center.x, BoxHalf + ProbeRadius * 0.5, Tolerance));
}

// 막는 응답만 닿은 것이다.
TEST(PhysicsActorCollisionQuery_Channel) {
    QueryScene scene;
    REQUIRE(scene.isReady);
    scene.Respond(scene.pawn, CollisionChannel::Visibility, CollisionResponse::Ignore);
    scene.Respond(scene.pawn, CollisionChannel::Camera, CollisionResponse::Overlap);
    CollisionTrace trace = Down();
    CHECK(trace.channel == CollisionChannel::Visibility);
    CHECK(scene.Hits(trace, 0.0));
    trace.channel = CollisionChannel::Camera;
    CHECK(scene.Hits(trace, 0.0));
    trace.channel = CollisionChannel::WorldDynamic;
    CHECK(scene.Hits(trace, QueryScene::PawnTop));
    trace.channel = CollisionChannel::Camera;
    scene.Respond(scene.floor, CollisionChannel::Camera, CollisionResponse::Overlap);
    CHECK(scene.Misses(trace, CollisionTraceResult::Clear));
    // 고른 것이 아닌 값은 읽지 않는다.
    trace.channel = CollisionChannel::Visibility;
    trace.profile = "Missing";
    trace.objectTypes = CollisionObjectTypeBit(CollisionChannel::Pawn);
    CHECK(scene.Hits(trace, 0.0));
}

TEST(PhysicsActorCollisionQuery_ObjectTypes) {
    QueryScene scene;
    REQUIRE(scene.isReady);
    // 물체 종류로 물으면 응답은 상관없다.
    for (const CollisionChannel channel :
         {CollisionChannel::Visibility, CollisionChannel::WorldStatic, CollisionChannel::Pawn}) {
        scene.Respond(scene.pawn, channel, CollisionResponse::Ignore);
    }

    constexpr uint64 Pawn = CollisionObjectTypeBit(CollisionChannel::Pawn);
    constexpr uint64 Static = CollisionObjectTypeBit(CollisionChannel::WorldStatic);
    constexpr uint64 Visibility = CollisionObjectTypeBit(CollisionChannel::Visibility);
    constexpr uint64 Camera = CollisionObjectTypeBit(CollisionChannel::Camera);
    CollisionTrace trace = Down();
    trace.filter = CollisionTraceFilter::ObjectTypes;
    trace.objectTypes = Pawn;
    CHECK(scene.Hits(trace, QueryScene::PawnTop));
    trace.objectTypes = Static;
    CHECK(scene.Hits(trace, 0.0));
    trace.objectTypes = Static | Pawn;
    CHECK(scene.Hits(trace, QueryScene::PawnTop));
    trace.objectTypes = Static | Visibility | Camera;
    CHECK(scene.Hits(trace, 0.0));
    trace.objectTypes = CollisionObjectTypeBit(CollisionChannel::PhysicsBody);
    CHECK(scene.Misses(trace, CollisionTraceResult::Clear));
    // 질의 채널은 물체의 종류가 아니다.
    for (const uint64 types : {uint64{0}, Visibility, Visibility | Camera}) {
        trace.objectTypes = types;
        CHECK(scene.Misses(trace, CollisionTraceResult::InvalidFilter));
    }
}

TEST(PhysicsActorCollisionQuery_Profile) {
    QueryScene scene;
    REQUIRE(scene.isReady);
    const ObjectHandle crate =
        scene.Add(Vec3d(0.0, 0.0, PawnHeight + 200.0), CollisionChannel::WorldDynamic);
    REQUIRE(!crate.IsNull());
    // 상자 crate는 profile이 못 본 체한다. 옛 이름도 같다.
    CollisionTrace trace = Down();
    trace.filter = CollisionTraceFilter::Profile;
    for (const StringView name : {StringView("Walker"), StringView("OldWalker")}) {
        trace.profile = name;
        CHECK(scene.Hits(trace, QueryScene::PawnTop));
    }

    // 그 물체의 종류에 응답하지 않는 것도 지나친다.
    scene.Respond(scene.pawn, CollisionChannel::Pawn, CollisionResponse::Ignore);
    CHECK(scene.Hits(trace, 0.0));

    // World에 묻지 않으므로 World의 경고도 없다.
    WarningCounter warnings;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    LogSystem logs(scene.bodies.allocator, config);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    // 처음에는 설치하기 전에 버린 기록의 수를 알린다.
    (void)logs.Pump();
    warnings.count = 0;
    for (const StringView name : {StringView("Missing"), StringView()}) {
        trace.profile = name;
        CHECK(scene.Misses(trace, CollisionTraceResult::InvalidFilter));
    }

    (void)logs.Pump();
    CHECK(warnings.count == 0);
    // World에 바로 물으면 경고하고 바닥을 찾는다.
    CHECK(LineTraceTest(*scene.bodies.world, trace.start, trace.end,
                        QueryFilter::ByProfile("Missing"), {}));
    (void)logs.Pump();
    CHECK(warnings.count == 1);
}

// 무시하는 것은 준 Actor의 body뿐이다.
TEST(PhysicsActorCollisionQuery_IgnoresItsActor) {
    QueryScene scene;
    REQUIRE(scene.isReady);
    for (const double radius : {0.0, ProbeRadius}) {
        CollisionTrace trace = Down();
        trace.radius = radius;
        CHECK(scene.Hits(trace, 0.0, scene.Owner(scene.pawn)));
        CHECK(scene.Hits(trace, QueryScene::PawnTop, scene.Owner(scene.floor)));
        trace.start.z = PawnHeight;
        CHECK(scene.Hits(trace, 0.0, scene.Owner(scene.pawn)));
        trace.end.z = BoxHalf;
        CHECK(scene.Misses(trace, CollisionTraceResult::Clear, scene.Owner(scene.pawn)));
    }
}

// 단순한 모양과 삼각형은 따로 본다.
TEST(PhysicsActorCollisionQuery_ComplexOrSimple) {
    constexpr double Aside = 500.0;
    constexpr double ComplexHeight = 200.0;
    QueryScene scene;
    REQUIRE(scene.isReady);
    BodyShapeElement elements[2] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf)),
                                    BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    elements[0].complexQuery = false;
    elements[1].center = Vec3d(0.0, 0.0, ComplexHeight);
    elements[1].simpleQuery = false;
    BodyCreateDesc desc;
    desc.component = scene.floor;
    desc.actor = scene.Owner(scene.floor);
    desc.geometry = Span<const BodyShapeElement>(elements, 2);
    desc.worldTransform.translation = Vec3d(Aside, 0.0, 0.0);
    desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
    PhysicsScene* const physics = scene.bodies.world->GetPhysicsScene();
    REQUIRE(physics != nullptr);
    const auto body = physics->CreateBody(desc);
    REQUIRE(body);
    for (const double radius : {0.0, ProbeRadius}) {
        CollisionTrace trace = Down(Aside);
        trace.radius = radius;
        CHECK(scene.Hits(trace, BoxHalf));
        trace.traceComplex = true;
        CHECK(scene.Hits(trace, ComplexHeight + BoxHalf));
    }

    physics->DestroyBody(body.Value());
}

TEST(PhysicsActorCollisionQuery_StartsInside) {
    QueryScene scene;
    REQUIRE(scene.isReady);
    CollisionTrace line = Down();
    line.start.z = PawnHeight;
    CHECK(scene.Trace(line) == CollisionTraceResult::Hit);
    CHECK(scene.hit.position == line.start && scene.hit.center == line.start);
    CHECK(NearVector(scene.hit.normal, Vec3d(0.0, 0.0, 1.0), NormalTolerance));

    // 구는 가장 가까운 면 쪽으로 밀려난다. 움직이는 쪽은 상관없다.
    CollisionTrace sphere = line;
    sphere.radius = ProbeRadius;
    sphere.start.x = BoxHalf - 1.0;
    sphere.end = Vec3d(0.0, 0.0, PawnHeight);
    CHECK(scene.Trace(sphere) == CollisionTraceResult::Hit);
    CHECK(scene.hit.center == sphere.start);
    CHECK(NearVector(scene.hit.normal, Vec3d(1.0, 0.0, 0.0), 0.01));
}

TEST(PhysicsActorCollisionQuery_WithoutLength) {
    QueryScene scene;
    REQUIRE(scene.isReady);
    CollisionTrace trace = Down();
    trace.start = trace.end = Vec3d(0.0, 0.0, PawnHeight);
    CHECK(scene.Misses(trace, CollisionTraceResult::Clear));
    trace.radius = ProbeRadius;
    CHECK(scene.Trace(trace) == CollisionTraceResult::Hit);
    CHECK(scene.hit.center == trace.start);
    trace.start = trace.end = Vec3d(0.0, 0.0, PawnHeight - BoxHalf - 2.0 * ProbeRadius);
    CHECK(scene.Misses(trace, CollisionTraceResult::Clear));
}

// 물리 장면이 없어도 고르는 값은 확인한다.
TEST(PhysicsActorCollisionQuery_WithoutPhysics) {
    QueryScene scene(false);
    REQUIRE(scene.isReady);
    CollisionTrace trace = Down();
    for (const double radius : {0.0, ProbeRadius}) {
        trace.radius = radius;
        trace.filter = CollisionTraceFilter::Channel;
        CHECK(scene.Misses(trace, CollisionTraceResult::Clear));
        trace.filter = CollisionTraceFilter::Profile;
        trace.profile = "Walker";
        CHECK(scene.Misses(trace, CollisionTraceResult::Clear));
        trace.profile = "Missing";
        CHECK(scene.Misses(trace, CollisionTraceResult::InvalidFilter));
        trace.filter = CollisionTraceFilter::ObjectTypes;
        CHECK(scene.Misses(trace, CollisionTraceResult::InvalidFilter));
    }
}

} // namespace physics_actor_collision_query_tests_file
