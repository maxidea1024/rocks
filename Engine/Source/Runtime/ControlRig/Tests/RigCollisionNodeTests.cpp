#include "RigNodeCase.h"
#include "RigSpatialRandom.h"
#include "RigTimedProbe.h"

#include <Base/InitializerList.h>
#include <Collision/CollisionQuery.h>
#include <ControlRig/RigCollisionTraceProperties.generated.h>
#include <ControlRig/RigCollisionTraceProperties.h>
#include <Platform/PlatformMath.h>

// World의 충돌을 묻는 노드를 가짜 상대로 시험한다(Docs/Design/ControlRig 17.8절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_collision_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView LineTrace = "Rig.LineTrace";
constexpr StringView SphereTrace = "Rig.SphereTrace";
constexpr StringView CollisionNodeNames[] = {LineTrace, SphereTrace};

// 물음 하나가 쓰는 명령의 수다(17.3절).
constexpr uint64 TraceCost = 256;

enum TracePin : uint32 {
    Start,
    End,
    LineFilter,
    Radius = LineFilter,
    SphereFilter
};

enum TraceOutput : uint32 {
    Hit,
    Position,
    Normal,
    Center
};

const Vec3d Up(0.0, 0.0, 1.0);

// 받은 물음을 적고 정한 답을 준다.
class FakeQuery final : public CollisionQuery {
public:
    CollisionTraceResult Trace(const CollisionTrace& trace,
                               CollisionTraceHit& hit) const noexcept override {
        ++count;
        asked = trace;
        asked.profile = StringView();
        profileBytes = trace.profile.ByteCount();
        CHECK(profileBytes <= sizeof(profile));
        platform::MemoryCopy(profile, trace.profile.Data(), profileBytes);
        if (plane) {
            return AskPlane(trace, hit);
        }

        if (result == CollisionTraceResult::Hit) {
            hit = answer;
        }

        return result;
    }

    StringView Profile() const noexcept {
        return StringView(profile, profileBytes);
    }

    CollisionTraceResult result = CollisionTraceResult::Hit;
    CollisionTraceHit answer;
    // World의 평면 하나로 답한다. normal과 원점에서의 거리다.
    bool plane = false;
    Vec3d planeNormal;
    double planeDistance = 0.0;
    mutable uint32 count = 0;
    mutable CollisionTrace asked;
    mutable char profile[64] = {};
    mutable usize profileBytes = 0;

private:
    CollisionTraceResult AskPlane(const CollisionTrace& trace,
                                  CollisionTraceHit& hit) const noexcept {
        const double from = Dot(trace.start, planeNormal) - planeDistance;
        const double to = Dot(trace.end, planeNormal) - planeDistance;
        if (from <= 0.0 || to >= 0.0) {
            return CollisionTraceResult::Clear;
        }

        hit.position = trace.start + (trace.end - trace.start) * (from / (from - to));
        hit.center = hit.position;
        hit.normal = planeNormal;
        return CollisionTraceResult::Hit;
    }
};

RigNodeSettings Selecting(CollisionTraceFilter filter, bool traceComplex = true) noexcept {
    return RigNodeSettings::With<RigCollisionTraceProperties>(
        [filter, traceComplex](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteEnum("filter", filter));
            CHECK(writer.WriteBool("traceComplex", traceComplex));
        });
}

struct TraceScene : RigNodeProbe {
    explicit TraceScene(StringView key, const RigNodeSettings& settings = {}) noexcept
        : RigNodeProbe(key, Type::Float, settings), isSphere(key == SphereTrace) {
        input.collision = &query;
        query.answer.position = Vec3d(1.0, 2.0, 3.0);
        query.answer.center = Vec3d(1.0, 2.0, 8.0);
        query.answer.normal = Up;
        Input(Start).Get<Vec3d>() = Vec3d(0.0, 0.0, 50.0);
        Input(End).Get<Vec3d>() = Vec3d(0.0, 0.0, -50.0);
    }

    RigValueSlot Filter() noexcept {
        return Input(isSphere ? SphereFilter : LineFilter);
    }

    // 닿지 않은 답인지다.
    bool IsMiss() noexcept {
        return !Output(Hit).Get<bool>() && Output(Position).Get<Vec3d>() == Vec3d() &&
               Output(Normal).Get<Vec3d>() == Up &&
               (!isSphere || Output(Center).Get<Vec3d>() == Vec3d());
    }

    // 알리지 않고 닿지 않았다고 답하는지다.
    bool Misses() noexcept {
        const RigExecuteResult result = Run();
        return result.isComplete && result.failureCount == 0 && IsMiss();
    }

    // 묻지 않고 오류를 알리는지다.
    bool Refuses(RigNodeError error) noexcept {
        const uint32 before = query.count;
        const bool isRight = IsFailure(Run(), error, RigElementKey());
        return isRight && query.count == before && IsMiss();
    }

    bool Hits() noexcept {
        const RigExecuteResult result = Run();
        return result.isComplete && result.failureCount == 0 && Output(Hit).Get<bool>();
    }

    FakeQuery query;
    bool isSphere;
};

bool IsNear(const Vec3d& found, const Vec3d& expected, double tolerance = 1.0e-9) noexcept {
    return (found - expected).Length() <= tolerance;
}

} // namespace

} // namespace rig_collision_node_tests_file

namespace rocks::rig_test {

Span<const StringView> CollisionNodeTests() noexcept {
    return rig_collision_node_tests_file::CollisionNodeNames;
}

} // namespace rocks::rig_test

namespace rig_collision_node_tests_file {

// 핀과 속성이 물음에 그대로 간다.
TEST(RigCollision_AsksWithThePins) {
    {
        TraceScene line(LineTrace);
        CHECK(line.inputs.Size() == 3 && line.outputs.Size() == 3);
        CHECK(line.Hits());
        CHECK(line.query.count == 1);
        const CollisionTrace& asked = line.query.asked;
        CHECK(asked.start == Vec3d(0.0, 0.0, 50.0) && asked.end == Vec3d(0.0, 0.0, -50.0));
        CHECK(asked.radius == 0.0 && asked.traceComplex);
        CHECK(asked.filter == CollisionTraceFilter::Channel);
        CHECK(asked.channel == CollisionChannel::Visibility);
        CHECK(line.Output(Position).Get<Vec3d>() == Vec3d(1.0, 2.0, 3.0));
        CHECK(line.Output(Normal).Get<Vec3d>() == Up);
    }

    TraceScene sphere(SphereTrace, Selecting(CollisionTraceFilter::Channel, false));
    CHECK(sphere.inputs.Size() == 4 && sphere.outputs.Size() == 4);
    CHECK(sphere.Hits());
    CHECK(sphere.query.asked.radius == 5.0 && !sphere.query.asked.traceComplex);
    CHECK(sphere.Output(Center).Get<Vec3d>() == Vec3d(1.0, 2.0, 8.0));
    sphere.Input(Radius).Get<double>() = 12.5;
    sphere.Filter().Get<int32>() = static_cast<int32>(CollisionChannel::GameTraceChannel50);
    CHECK(sphere.Hits());
    CHECK(sphere.query.asked.radius == 12.5);
    CHECK(sphere.query.asked.channel == CollisionChannel::GameTraceChannel50);
    // 0 이하는 선이고 상대가 정한다.
    sphere.Input(Radius).Get<double>() = -1.0;
    CHECK(sphere.Hits());
    CHECK(sphere.query.asked.radius == -1.0);
}

TEST(RigCollision_AsksForObjectTypes) {
    for (const StringView key : CollisionNodeNames) {
        TraceScene scene(key, Selecting(CollisionTraceFilter::ObjectTypes));
        // 처음에는 비어 있다. UE처럼 WorldStatic으로 묻지 않는다.
        CHECK(scene.Refuses(Invalid));
        const RigValueSlot types = scene.Filter();
        CHECK(types.Resize(3));
        types.Values<int32>()[0] = 0;
        types.Values<int32>()[1] = 63;
        types.Values<int32>()[2] = 2;
        CHECK(scene.Hits());
        CHECK(scene.query.asked.filter == CollisionTraceFilter::ObjectTypes);
        CHECK(scene.query.asked.objectTypes == ((uint64{1} << 63) | 5));
        for (const int32 wrong : {64, -1, 200, Lowest, Highest}) {
            types.Values<int32>()[1] = wrong;
            CHECK(scene.Refuses(Invalid));
        }
    }
}

TEST(RigCollision_AsksForAProfile) {
    TraceScene scene(LineTrace, Selecting(CollisionTraceFilter::Profile));
    CHECK(scene.Refuses(Invalid));
    scene.Filter().Get<Name>() = scene.Text("Pawn");
    CHECK(scene.Hits());
    CHECK(scene.query.asked.filter == CollisionTraceFilter::Profile);
    CHECK(scene.query.Profile() == "Pawn");
    // 표에 없는 이름은 상대가 알려 준다.
    scene.query.result = CollisionTraceResult::InvalidFilter;
    CHECK(IsFailure(scene.Run(), Invalid, RigElementKey()));
    CHECK(scene.IsMiss());
}

TEST(RigCollision_RefusesWrongChannels) {
    TraceScene scene(SphereTrace);
    for (const int32 wrong : {64, -1, 200, Lowest, Highest}) {
        scene.Filter().Get<int32>() = wrong;
        CHECK(scene.Refuses(Invalid));
    }

    scene.Filter().Get<int32>() = 63;
    CHECK(scene.Hits());
}

// 앞의 답이 남지 않는다.
TEST(RigCollision_AMissClearsTheAnswer) {
    TraceScene scene(SphereTrace);
    CHECK(scene.Hits());
    scene.query.result = CollisionTraceResult::Clear;
    CHECK(scene.Misses());
    CHECK(scene.query.count == 2);
    // 상대가 없으면 닿지 않은 것이다. 편집기의 미리 보기가 그렇다.
    scene.input.collision = nullptr;
    CHECK(scene.Misses());
    CHECK(scene.query.count == 2);
    // 그래도 뜻이 없는 값은 알린다.
    scene.Filter().Get<int32>() = 64;
    CHECK(scene.Refuses(Invalid));
}

TEST(RigCollision_RefusesPlacesThatAreNotFinite) {
    TraceScene scene(SphereTrace);
    for (const uint32 pin : {Start, End}) {
        const Vec3d given = scene.Input(pin).Get<Vec3d>();
        for (const double wrong : {NotNumber, platform::PlatformMath::Infinity<double>()}) {
            scene.Input(pin).Get<Vec3d>() = Vec3d(0.0, wrong, 0.0);
            CHECK(scene.Refuses(NotFinite));
        }

        scene.Input(pin).Get<Vec3d>() = given;
    }

    for (const double wrong : {NotNumber, platform::PlatformMath::Infinity<double>()}) {
        scene.Input(Radius).Get<double>() = wrong;
        CHECK(scene.Refuses(NotFinite));
    }

    scene.Input(Radius).Get<double>() = 1.0;
    CHECK(scene.Hits());
    // World로 바꾸다 넘친다.
    scene.input.rigToWorld.scale = Vec3d(1.0, 1.0, 1.0e10);
    scene.Input(Start).Get<Vec3d>() = Vec3d(0.0, 0.0, 1.0e300);
    CHECK(scene.Refuses(NotFinite));
}

TEST(RigCollision_RefusesSpheresThatAreTooLarge) {
    TraceScene scene(SphereTrace);
    scene.Input(Radius).Get<double>() = 1.0e9;
    CHECK(scene.Hits());
    for (const double wrong : {1.001e9, 1.0e39, 1.0e300}) {
        scene.Input(Radius).Get<double>() = wrong;
        CHECK(scene.Refuses(Invalid));
    }

    // 0 이하는 크기와 상관없이 선이다.
    scene.Input(Radius).Get<double>() = -1.0e300;
    CHECK(scene.Hits());
}

TEST(RigCollision_RefusesTracesThatAreTooLong) {
    TraceScene scene(LineTrace);
    scene.Input(Start).Get<Vec3d>() = Vec3d();
    scene.Input(End).Get<Vec3d>() = Vec3d(1.0e9, 0.0, 0.0);
    CHECK(scene.Hits());
    scene.Input(End).Get<Vec3d>() = Vec3d(1.001e9, 0.0, 0.0);
    CHECK(scene.Refuses(Invalid));
    // 길이의 제곱이 넘친다.
    scene.Input(End).Get<Vec3d>() = Vec3d(1.0e200, 0.0, 0.0);
    CHECK(scene.Refuses(Invalid));
    // 길이는 World에서 잰다.
    scene.Input(End).Get<Vec3d>() = Vec3d(1.0e8, 0.0, 0.0);
    scene.input.rigToWorld.scale = Vec3d(20.0, 1.0, 1.0);
    CHECK(scene.Refuses(Invalid));
    // 멀리 있는 것은 괜찮다.
    scene.input.rigToWorld = At(1.0e12, 0.0, 0.0);
    CHECK(scene.Hits());
}

// 물음은 World의 자리로, 답은 rig의 자리로 바꾼다. 반지름은 World의 것이다.
TEST(RigCollision_ConvertsPlaces) {
    TraceScene scene(SphereTrace);
    Transform3d rig = At(100.0, 200.0, 300.0);
    rig.rotation = About(Up, 90.0);
    rig.scale = Vec3d(2.0, 3.0, 4.0);
    scene.input.rigToWorld = rig;
    scene.Input(Start).Get<Vec3d>() = Vec3d(1.0, 1.0, 1.0);
    scene.Input(End).Get<Vec3d>() = Vec3d(-1.0, 0.0, 0.0);
    scene.query.answer.position = Vec3d(97.0, 202.0, 304.0);
    scene.query.answer.center = Vec3d(94.0, 204.0, 308.0);
    CHECK(scene.Hits());
    CHECK(IsNear(scene.query.asked.start, Vec3d(97.0, 202.0, 304.0)));
    CHECK(IsNear(scene.query.asked.end, Vec3d(100.0, 198.0, 300.0)));
    CHECK(scene.query.asked.radius == 5.0);
    CHECK(IsNear(scene.Output(Position).Get<Vec3d>(), Vec3d(1.0, 1.0, 1.0)));
    CHECK(IsNear(scene.Output(Center).Get<Vec3d>(), Vec3d(2.0, 2.0, 2.0)));
}

// UE는 크기로 나누어 (0.354, 0.707, 0)을 낸다. 면에 수직이 아니다.
TEST(RigCollision_ConvertsNormals) {
    TraceScene scene(LineTrace);
    const double half = math::Sqrt(0.5);
    scene.input.rigToWorld.scale = Vec3d(2.0, 1.0, 1.0);
    scene.query.answer.normal = Vec3d(half, half, 0.0);
    CHECK(scene.Hits());
    CHECK(IsNear(scene.Output(Normal).Get<Vec3d>(),
                 Vec3d(2.0 / math::Sqrt(5.0), 1.0 / math::Sqrt(5.0), 0.0)));
    // 아주 작거나 큰 크기에서도 길이가 1이다.
    for (const double size : {1.0e-200, 1.0e-20, 1.0e5}) {
        scene.input.rigToWorld.scale = Vec3d(size, size, size);
        scene.query.answer.position = Vec3d();
        scene.Input(Start).Get<Vec3d>() = Up;
        CHECK(scene.Hits());
        CHECK(IsNear(scene.Output(Normal).Get<Vec3d>(), Vec3d(half, half, 0.0)));
    }
}

// 무작위로 놓은 rig에서, World의 평면에 닿은 답이 rig 공간의 평면 위에 있고 방향이 그 평면에
// 수직이다. 거울처럼 뒤집힌 크기도 바깥쪽을 가리킨다.
TEST(RigCollision_AnswersLieOnThePlane) {
    SpatialRandom random(20261229);
    uint32 hitCount = 0;
    for (uint32 round = 0; round < 500; ++round) {
        TraceScene scene(LineTrace);
        Transform3d rig;
        rig.translation = random.Vector(1000.0);
        rig.rotation = random.Rotation();
        const auto size = [&random]() noexcept {
            const double value = random.Between(0.2, 5.0);
            return random.Between(0.0, 1.0) < 0.3 ? -value : value;
        };
        rig.scale = Vec3d(size(), size(), size());
        scene.input.rigToWorld = rig;
        scene.query.plane = true;
        scene.query.planeNormal = random.Rotation().RotateVector(Up);
        scene.query.planeDistance =
            random.Between(-50.0, 50.0) + Dot(rig.translation, scene.query.planeNormal);
        const Vec3d start = random.Vector(100.0);
        scene.Input(Start).Get<Vec3d>() = start;
        scene.Input(End).Get<Vec3d>() = random.Vector(100.0);
        const RigExecuteResult result = scene.Run();
        CHECK(result.isComplete && result.failureCount == 0);
        if (!scene.Output(Hit).Get<bool>()) {
            CHECK(scene.IsMiss());
            continue;
        }

        ++hitCount;
        const Vec3d position = scene.Output(Position).Get<Vec3d>();
        const Vec3d normal = scene.Output(Normal).Get<Vec3d>();
        CHECK(math::Abs(normal.Length() - 1.0) < 1.0e-9);
        // 평면 위의 다른 점을 rig 공간으로 옮겨도 normal에 수직인 쪽에 있다.
        for (uint32 other = 0; other < 3; ++other) {
            const Vec3d any = random.Vector(100.0) + rig.translation;
            const Vec3d& facing = scene.query.planeNormal;
            const Vec3d placed = any - facing * (Dot(any, facing) - scene.query.planeDistance);
            const Vec3d turned = rig.rotation.UnrotateVector(placed - rig.translation);
            const Vec3d inRig(turned.x / rig.scale.x, turned.y / rig.scale.y,
                              turned.z / rig.scale.z);
            CHECK(math::Abs(Dot(inRig - position, normal)) < 1.0e-6);
        }

        CHECK(Dot(start - position, normal) > 0.0);
    }

    CHECK(hitCount > 100);
}

// 크기가 0이면 되돌릴 수 없다. 줄였다 키우는 캐릭터에서 흔하므로 알리지 않는다.
TEST(RigCollision_ZeroScaleHitsNothing) {
    TraceScene scene(SphereTrace);
    for (const Vec3d& scale : {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 0.0), Vec3d(0.0, 1.0, 1.0)}) {
        scene.input.rigToWorld.scale = scale;
        CHECK(scene.Misses());
        CHECK(scene.query.count == 0);
    }
}

// 되돌린 답이 유한하지 않으면 쓰지 않는다.
TEST(RigCollision_RefusesAnswersThatAreNotFinite) {
    TraceScene scene(SphereTrace);
    scene.query.answer.position = Vec3d(NotNumber, 0.0, 0.0);
    CHECK(IsFailure(scene.Run(), NotFinite, RigElementKey()));
    CHECK(scene.IsMiss());
    scene.query.answer.position = Vec3d(1.0, 0.0, 0.0);
    scene.input.rigToWorld.scale = Vec3d(1.0e-310, 1.0e-310, 1.0e-310);
    CHECK(IsFailure(scene.Run(), NotFinite, RigElementKey()));
    CHECK(scene.IsMiss());
}

// 상대가 없어도 같은 만큼 세므로 편집기와 게임의 한도가 같다.
TEST(RigCollision_CountsWork) {
    for (const bool hasQuery : {true, false}) {
        TraceScene scene(LineTrace);
        scene.input.collision = hasQuery ? &scene.query : nullptr;
        scene.input.maxInstructions = TraceCost;
        const RigExecuteResult stopped = scene.Run();
        CHECK(!stopped.isComplete);
        CHECK(scene.query.count == 0);
        scene.input.maxInstructions = TraceCost + 16;
        const RigExecuteResult ran = scene.Run();
        CHECK(ran.isComplete);
        CHECK(scene.query.count == (hasQuery ? 1u : 0u));
    }
}

// 반복 안에서는 차례마다 묻고, 큰 반복은 한도에서 멈춘다.
TEST(RigCollision_AsksInEachIteration) {
    for (const uint32 count : {5u, 100000u}) {
        RigScene scene;
        RigTestTables t(scene.allocator);
        const RigOperand hit = t.Variable(scene.Text("hit"), t.Constant(Type::Bool, 0), true);
        const RigOperand position =
            t.Variable(scene.Text("position"), t.Constant(Type::Vec3, 0.0, 0.0, 0.0), true);
        const RigOperand normal =
            t.Variable(scene.Text("normal"), t.Constant(Type::Vec3, 0.0, 0.0, 0.0), true);
        t.Event(RigEvent::Forward);
        const uint32 loop = t.BeginLoop(t.Constant(Type::Int, static_cast<int32>(count)));
        (void)t.Call(LineTrace, t.Constant(Type::Vec3, 0.0, 0.0, 0.0),
                     t.Constant(Type::Vec3, 0.0, 0.0, 0.0), t.Constant(Type::Enum, 3), hit,
                     position, normal);
        t.EndLoop(loop);
        (void)t.Emit(RigOpcode::End);
        RigProgram program(scene.allocator);
        REQUIRE(program.Link(t.View(), EngineRigNodes(), scene.names));
        RigProgramRunner runner(scene.allocator);
        REQUIRE(runner.Create(program, scene.hierarchy));
        const FakeQuery query;
        RigExecuteInput input;
        input.collision = &query;
        const RigExecuteResult result = runner.Execute(0, input);
        CHECK(result.isComplete == (count == 5));
        CHECK(count == 5 ? query.count == 5 : query.count <= input.maxInstructions / TraceCost);
        CHECK(program.ChangesWithoutInput());
    }
}

// 닿은 물음도 돌면서 할당하지 않는다.
TEST(RigCollision_DoesNotAllocate) {
    for (const CollisionTraceFilter filter :
         {CollisionTraceFilter::Channel, CollisionTraceFilter::ObjectTypes,
          CollisionTraceFilter::Profile}) {
        TraceScene scene(SphereTrace, Selecting(filter));
        if (filter == CollisionTraceFilter::ObjectTypes) {
            CHECK(scene.Filter().Resize(2));
        } else if (filter == CollisionTraceFilter::Profile) {
            scene.Filter().Get<Name>() = scene.Text("Pawn");
        }

        CHECK(scene.Hits());
        const auto before = scene.counting.Attempts();
        CHECK(scene.Hits());
        CHECK(scene.counting.Attempts() == before);
    }
}

} // namespace rig_collision_node_tests_file
