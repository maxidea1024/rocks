// Jolt float·double 위치 build 비교 probe다(Docs/Design/PhysicsModule 10.3절 PH11a — 전체 구현
// 계획 16.5절 PC07 비용 비교). run.py가 저장소 Jolt 원본을 build마다(JPH_DOUBLE_PRECISION
// 있음·없음) 컴파일해 이 원본과 링크한다. 장면 셋을 돌려 JSON 한 줄씩 출력한다:
// - pile: 바닥 위 상자 1000개 낙하, step 평균 시간(ms).
// - query: pile 뒤 ray 10000개·구 sweep 2000개, 질의 한 번 평균 시간(us).
// - stack: 원점에서 d만큼 옮긴 상자 8개 탑, d = 0 결과와의 최대 위치 차(m)·최대 속도·잠듦.
// Rocks 빌드 밖에서 컴파일하므로 Rocks 헤더를 쓰지 않는다. 단위는 Jolt 그대로(m·s, Y 위).
//
// 사용: JoltPrecisionProbe

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/IssueReporting.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/Memory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <chrono>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <crtdbg.h>
#endif

namespace {

constexpr float StepSeconds = 1.0f / 60.0f;
constexpr int PileSteps = 600;
constexpr int PileSide = 10;
constexpr float PileHalf = 0.25f;
constexpr float PileSpacing = 0.6f;
constexpr float PileBaseHeight = 1.0f;
constexpr float FloorHalfExtent = 50.0f;
constexpr float FloorHalfThickness = 0.5f;
constexpr int RaySide = 100;
constexpr float RaySpan = 8.0f;
constexpr float RayStartHeight = 20.0f;
constexpr float RayLength = 40.0f;
constexpr int SweepColumns = 50;
constexpr int SweepRows = 40;
constexpr float SweepRadius = 0.3f;
constexpr int QueryPasses = 10;
constexpr int StackCount = 8;
constexpr float StackHalf = 0.5f;
constexpr float StackFloorHalf = 5.0f;
constexpr int StackSteps = 600;
constexpr double StackDistances[] = {0.0, 1000.0, 10000.0, 50000.0, 100000.0};
constexpr int StackDistanceCount = sizeof(StackDistances) / sizeof(StackDistances[0]);
constexpr JPH::uint MaxBodies = 2048;
constexpr JPH::uint MaxBodyPairs = 65536;
constexpr JPH::uint MaxContactConstraints = 65536;
constexpr JPH::uint TempAllocatorBytes = 64 * 1024 * 1024;

// object 층: 0 = 움직이지 않음, 1 = 움직임. broadphase 층도 같은 둘이다.
constexpr JPH::ObjectLayer NonMovingLayer = 0;
constexpr JPH::ObjectLayer MovingLayer = 1;
constexpr JPH::uint LayerCount = 2;

[[noreturn]] void Fail(const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    vfprintf(stderr, format, arguments);
    va_end(arguments);
    fputc('\n', stderr);
    fflush(stderr);
    _exit(1);
}

#ifdef JPH_ENABLE_ASSERTS
bool OnAssertFailed(const char* expression, const char* message, const char* file, JPH::uint line) {
    Fail("Jolt assert failed: %s (%s) %s:%u", expression, message != nullptr ? message : "", file,
         static_cast<unsigned>(line));
}
#endif

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override {
        return LayerCount;
    }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return JPH::BroadPhaseLayer(static_cast<JPH::BroadPhaseLayer::Type>(layer));
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
        return layer.GetValue() == NonMovingLayer ? "NonMoving" : "Moving";
    }
#endif
};

class ObjectVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broadPhase) const override {
        return layer == MovingLayer || broadPhase.GetValue() == MovingLayer;
    }
};

class ObjectPairs final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer first, JPH::ObjectLayer second) const override {
        return first == MovingLayer || second == MovingLayer;
    }
};

const char* BuildName() {
#ifdef JPH_DOUBLE_PRECISION
    return "double";
#else
    return "float";
#endif
}

double NowSeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// 장면 하나다. 시스템·job·임시 할당기를 함께 가진다.
struct Scene {
    Scene() : temp(TempAllocatorBytes), jobs(JPH::cMaxPhysicsJobs) {
        system.Init(MaxBodies, 0, MaxBodyPairs, MaxContactConstraints, broadPhase,
                    objectVsBroadPhase, objectPairs);
    }

    JPH::BodyID AddBox(const JPH::Vec3& half, JPH::RVec3Arg position, JPH::EMotionType motion) {
        const JPH::ObjectLayer layer =
            motion == JPH::EMotionType::Static ? NonMovingLayer : MovingLayer;
        JPH::BodyCreationSettings settings(new JPH::BoxShape(half), position,
                                           JPH::Quat::sIdentity(), motion, layer);
        const JPH::EActivation activation = motion == JPH::EMotionType::Static
                                                ? JPH::EActivation::DontActivate
                                                : JPH::EActivation::Activate;
        const JPH::BodyID id = system.GetBodyInterface().CreateAndAddBody(settings, activation);
        if (id.IsInvalid()) {
            Fail("body creation failed");
        }

        return id;
    }

    void Step() {
        const JPH::EPhysicsUpdateError error = system.Update(StepSeconds, 1, &temp, &jobs);
        if (error != JPH::EPhysicsUpdateError::None) {
            Fail("physics update error %u", static_cast<unsigned>(error));
        }
    }

    BroadPhaseLayers broadPhase;
    ObjectVsBroadPhase objectVsBroadPhase;
    ObjectPairs objectPairs;
    JPH::TempAllocatorImpl temp;
    JPH::JobSystemSingleThreaded jobs;
    JPH::PhysicsSystem system;
};

void RunPileAndQuery() {
    Scene scene;
    scene.AddBox(JPH::Vec3(FloorHalfExtent, FloorHalfThickness, FloorHalfExtent),
                 JPH::RVec3(0.0, -FloorHalfThickness, 0.0), JPH::EMotionType::Static);
    const float origin = -0.5f * PileSpacing * static_cast<float>(PileSide - 1);
    for (int y = 0; y < PileSide; ++y) {
        for (int z = 0; z < PileSide; ++z) {
            for (int x = 0; x < PileSide; ++x) {
                const JPH::RVec3 position(origin + PileSpacing * static_cast<float>(x),
                                          PileBaseHeight + PileSpacing * static_cast<float>(y),
                                          origin + PileSpacing * static_cast<float>(z));
                scene.AddBox(JPH::Vec3::sReplicate(PileHalf), position, JPH::EMotionType::Dynamic);
            }
        }
    }

    scene.system.OptimizeBroadPhase();
    const double pileStart = NowSeconds();
    for (int step = 0; step < PileSteps; ++step) {
        scene.Step();
    }

    const double pileSeconds = NowSeconds() - pileStart;
    printf("{\"build\":\"%s\",\"scene\":\"pile\",\"stepMs\":%.6f}\n", BuildName(),
           1000.0 * pileSeconds / PileSteps);

    const JPH::NarrowPhaseQuery& query = scene.system.GetNarrowPhaseQuery();
    // 질의는 QueryPasses 번 되풀이해 잰다(한 번은 수 ms라 잡음이 크다). hit 수는 한 번 몫이다.
    int rayHits = 0;
    const double rayStart = NowSeconds();
    for (int pass = 0; pass < QueryPasses; ++pass) {
        for (int row = 0; row < RaySide; ++row) {
            for (int column = 0; column < RaySide; ++column) {
                const float x =
                    -0.5f * RaySpan + RaySpan * static_cast<float>(column) / (RaySide - 1);
                const float z = -0.5f * RaySpan + RaySpan * static_cast<float>(row) / (RaySide - 1);
                const JPH::RRayCast ray(JPH::RVec3(x, RayStartHeight, z),
                                        JPH::Vec3(0.0f, -RayLength, 0.0f));
                JPH::RayCastResult hit;
                if (query.CastRay(ray, hit) && pass == 0) {
                    ++rayHits;
                }
            }
        }
    }

    const double raySeconds = NowSeconds() - rayStart;
    const JPH::SphereShape sphere(SweepRadius);
    const JPH::ShapeCastSettings castSettings;
    int sweepHits = 0;
    const double sweepStart = NowSeconds();
    for (int pass = 0; pass < QueryPasses; ++pass) {
        for (int row = 0; row < SweepRows; ++row) {
            for (int column = 0; column < SweepColumns; ++column) {
                const float x =
                    -0.5f * RaySpan + RaySpan * static_cast<float>(column) / (SweepColumns - 1);
                const float z =
                    -0.5f * RaySpan + RaySpan * static_cast<float>(row) / (SweepRows - 1);
                const JPH::RMat44 start =
                    JPH::RMat44::sTranslation(JPH::RVec3(x, RayStartHeight, z));
                const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
                    &sphere, JPH::Vec3::sOne(), start, JPH::Vec3(0.0f, -RayLength, 0.0f));
                JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
                query.CastShape(cast, castSettings, JPH::RVec3(x, 0.0f, z), collector);
                if (collector.HadHit() && pass == 0) {
                    ++sweepHits;
                }
            }
        }
    }

    const double sweepSeconds = NowSeconds() - sweepStart;
    printf("{\"build\":\"%s\",\"scene\":\"query\",\"rayUs\":%.6f,\"sweepUs\":%.6f,\"rayHits\":%d,"
           "\"sweepHits\":%d}\n",
           BuildName(), 1.0e6 * raySeconds / (QueryPasses * RaySide * RaySide),
           1.0e6 * sweepSeconds / (QueryPasses * SweepRows * SweepColumns), rayHits, sweepHits);
}

struct StackResult {
    double offsets[StackCount][3] = {};
    double maxSpeed = 0.0;
    bool asleep = true;
};

StackResult RunStack(double distance) {
    Scene scene;
    const JPH::RVec3 base(distance, 0.0, distance);
    scene.AddBox(JPH::Vec3(StackFloorHalf, FloorHalfThickness, StackFloorHalf),
                 base + JPH::RVec3(0.0, -FloorHalfThickness, 0.0), JPH::EMotionType::Static);
    JPH::BodyID boxes[StackCount];
    for (int index = 0; index < StackCount; ++index) {
        const double height = StackHalf + 2.0 * StackHalf * index;
        boxes[index] = scene.AddBox(JPH::Vec3::sReplicate(StackHalf),
                                    base + JPH::RVec3(0.0, height, 0.0), JPH::EMotionType::Dynamic);
    }

    for (int step = 0; step < StackSteps; ++step) {
        scene.Step();
    }

    StackResult result;
    const JPH::BodyInterface& bodies = scene.system.GetBodyInterface();
    for (int index = 0; index < StackCount; ++index) {
        const JPH::RVec3 position = bodies.GetPosition(boxes[index]);
        // 거리를 double로 빼서 상대 위치를 얻는다(float build의 반올림은 이미 position에 들어
        // 있다).
        result.offsets[index][0] = static_cast<double>(position.GetX()) - distance;
        result.offsets[index][1] = static_cast<double>(position.GetY());
        result.offsets[index][2] = static_cast<double>(position.GetZ()) - distance;
        const double speed = static_cast<double>(bodies.GetLinearVelocity(boxes[index]).Length());
        result.maxSpeed = speed > result.maxSpeed ? speed : result.maxSpeed;
        result.asleep = result.asleep && !bodies.IsActive(boxes[index]);
    }

    return result;
}

void RunStacks() {
    StackResult reference;
    for (int which = 0; which < StackDistanceCount; ++which) {
        const double distance = StackDistances[which];
        const StackResult result = RunStack(distance);
        if (which == 0) {
            reference = result;
        }

        double maxError = 0.0;
        for (int index = 0; index < StackCount; ++index) {
            for (int axis = 0; axis < 3; ++axis) {
                const double error =
                    fabs(result.offsets[index][axis] - reference.offsets[index][axis]);
                maxError = error > maxError ? error : maxError;
            }
        }

        printf("{\"build\":\"%s\",\"scene\":\"stack\",\"distance\":%.1f,\"maxError\":%.9f,"
               "\"maxSpeed\":%.9f,"
               "\"asleep\":%s,\"topHeight\":%.9f}\n",
               BuildName(), distance, maxError, result.maxSpeed, result.asleep ? "true" : "false",
               result.offsets[StackCount - 1][1]);
    }
}

} // namespace

int main() {
#ifdef _WIN32
    // abort·assert가 대화상자를 띄우지 않게 한다(오류는 stderr로만).
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
    JPH::RegisterDefaultAllocator();
#ifdef JPH_ENABLE_ASSERTS
    JPH::AssertFailed = OnAssertFailed;
#endif
    if (!JPH::VerifyJoltVersionID()) {
        Fail("Jolt version ID mismatch");
    }

    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
    RunPileAndQuery();
    RunStacks();
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
    return 0;
}
