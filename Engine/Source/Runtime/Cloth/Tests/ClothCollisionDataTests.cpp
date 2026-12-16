#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothCollisionExtract.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothCollisionAxis.h"
#include "../Private/ClothSolverInternal.h"
#include "../Private/ClothSolverTestAccess.h"

#include <string.h>

// 천 충돌 CX5a 시험이다(Docs/Design/ClothSimulation 11.2.5절): physics asset 꺼내기, 캡슐 축, 형상
// 목록(종류 경계·순서·배율·상자 위치·비균등 scale Warning·뼈 번호), AddCloth 연결 검사.
using namespace rocks;
namespace cloth_collision_data_tests_file {

namespace {

// 시험 패키지 하나와 그 안의 physics asset이다(PhysicsAssets 시험과 같은 차림).
struct CollisionAssetRig {
    explicit CollisionAssetRig(uint64 id) noexcept {
        if (!env.Ready()) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                               PackageKind::Editor);
        if (!made) {
            return;
        }

        package = made.Value().Handle();
        handle = asset_test::Make<PhysicsAsset>(registry, GeneratedType<PhysicsAsset>::Id(),
                                                package, "");
        asset = asset_test::Pointer<PhysicsAsset>(registry, handle);
    }

    Name Intern(StringView text) noexcept {
        return env.names.TryIntern(text).Value();
    }

    // body를 더하고 fill로 형상을 채운다. 번호를 돌려준다(실패면 -1).
    template <class Fill>
    int32 AddBody(StringView bone, Fill fill) noexcept {
        ObjectRegistry& registry = *env.source;
        int32 index = -1;
        const Name name = Intern(bone);
        (void)asset_test::WithBorrow<PhysicsAsset>(
            registry, handle, [&](PhysicsAsset& value) noexcept {
                auto added = registry.AddElement(registry.OwnerAccess(), handle, value.bodies);
                if (!added) {
                    return false;
                }

                PhysicsAssetBody& body = value.bodies[added.Value()];
                body.boneName = name;
                index = static_cast<int32>(added.Value());
                return fill(body.geometry);
            });
        return index;
    }

    asset_test::AssetEnv env;
    ObjectHandle package;
    ObjectHandle handle;
    PhysicsAsset* asset = nullptr;
};

CollisionCapsule CollisionTestCapsule(const Vec3d& center, float radius, float length) noexcept {
    CollisionCapsule capsule;
    capsule.center = center;
    capsule.radius = radius;
    capsule.length = length;
    return capsule;
}

CollisionTaperedCapsule CollisionTestTapered(const Vec3d& center, float radius0, float radius1,
                                             float length) noexcept {
    CollisionTaperedCapsule tapered;
    tapered.center = center;
    tapered.radius0 = radius0;
    tapered.radius1 = radius1;
    tapered.length = length;
    return tapered;
}

bool CollisionTestSphere(const ClothCollisionSphere& sphere, int32 bone, const Vec3d& position,
                         float radius) noexcept {
    return sphere.bone == bone && sphere.localPosition == position && sphere.radius == radius;
}

ClothCollisionSphere CollisionTestMakeSphere(int32 bone, const Vec3d& position,
                                             float radius) noexcept {
    ClothCollisionSphere sphere;
    sphere.bone = bone;
    sphere.localPosition = position;
    sphere.radius = radius;
    return sphere;
}

ClothCollisionConnection CollisionTestMakeConnection(int32 sphere0, int32 sphere1) noexcept {
    ClothCollisionConnection connection;
    connection.sphere0 = sphere0;
    connection.sphere1 = sphere1;
    return connection;
}

// Cloth 범주 Warning template을 센다.
class CollisionLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 128;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != StringView("Cloth") || count >= MaxRecords) {
            return Result<void>::Success();
        }

        levels[count] = event.level;
        const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                ? event.messageTemplate.ByteCount()
                                : TextBytes - 1;
        memcpy(templates[count], event.messageTemplate.Data(), bytes);
        templates[count][bytes] = 0;
        ++count;
        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct CollisionLogs {
    CollisionLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    CollisionLogCapture capture;
    LogSystem logs;
    LogInstallScope installed{logs};
};

constexpr const char* CollisionTestScaleWarning =
    "A cloth has a non-uniform component scale; collision shapes use the X scale.";

} // namespace

// 꺼내기(11.2.2절): body 차례로 캡슐(길이 0 → 구) → 구 → 테이퍼드 캡슐(길이 0 → 큰 반경 구, 끝 부호
// 반대) → 상자, 실린더 무시, 없는 뼈 −1.
TEST(ClothCollisionData_Extract) {
    CollisionAssetRig rig(0xC105A001u);
    REQUIRE(rig.asset != nullptr);
    const int32 pelvis = rig.AddBody("pelvis", [](SimpleCollision& geometry) noexcept {
        CollisionSphere sphere;
        sphere.center = Vec3d(7.0, 8.0, 9.0);
        sphere.radius = 2.0f;
        CollisionBox box;
        box.center = Vec3d(1.0, 1.0, 1.0);
        box.rotation = Rotator<double>(0.0, 90.0, 0.0);
        box.size = Vec3d(2.0, 4.0, 6.0);
        CollisionCylinder cylinder;
        return geometry.capsules.TryPushBack(CollisionTestCapsule(Vec3d(1.0, 2.0, 3.0), 4.0f, 0.0f))
                   .IsOk() &&
               geometry.capsules
                   .TryPushBack(CollisionTestCapsule(Vec3d(0.0, 0.0, 0.0), 1.0f, 10.0f))
                   .IsOk() &&
               geometry.spheres.TryPushBack(sphere).IsOk() &&
               geometry.taperedCapsules
                   .TryPushBack(CollisionTestTapered(Vec3d(5.0, 5.0, 5.0), 3.0f, 5.0f, 0.0f))
                   .IsOk() &&
               geometry.taperedCapsules
                   .TryPushBack(CollisionTestTapered(Vec3d(0.0, 0.0, 1.0), 2.0f, 3.0f, 6.0f))
                   .IsOk() &&
               geometry.boxes.TryPushBack(box).IsOk() &&
               geometry.cylinders.TryPushBack(cylinder).IsOk();
    });
    REQUIRE(pelvis == 0);
    const int32 ghost = rig.AddBody("ghost", [](SimpleCollision& geometry) noexcept {
        CollisionSphere sphere;
        sphere.radius = 1.0f;
        return geometry.spheres.TryPushBack(sphere).IsOk();
    });
    REQUIRE(ghost == 1);

    const Name bones[] = {rig.Intern("root"), rig.Intern("pelvis")};
    SystemAllocator allocator;
    ClothCollisionData collision(allocator);
    REQUIRE(
        ExtractClothCollision(*rig.asset, nullptr, Span<const Name>(bones, 2), 1.25, collision));
    CHECK(collision.rootBoneScale == 1.25);
    REQUIRE(collision.usedBones.Size() == 2);
    CHECK(collision.usedBones[0] == 1);
    CHECK(collision.usedBones[1] == -1);
    REQUIRE(collision.spheres.Size() == 8);
    CHECK(CollisionTestSphere(collision.spheres[0], 0, Vec3d(1.0, 2.0, 3.0), 4.0f));
    CHECK(CollisionTestSphere(collision.spheres[1], 0, Vec3d(0.0, 0.0, -5.0), 1.0f));
    CHECK(CollisionTestSphere(collision.spheres[2], 0, Vec3d(0.0, 0.0, 5.0), 1.0f));
    CHECK(CollisionTestSphere(collision.spheres[3], 0, Vec3d(7.0, 8.0, 9.0), 2.0f));
    CHECK(CollisionTestSphere(collision.spheres[4], 0, Vec3d(5.0, 5.0, 5.0), 5.0f));
    CHECK(CollisionTestSphere(collision.spheres[5], 0, Vec3d(0.0, 0.0, 4.0), 2.0f));
    CHECK(CollisionTestSphere(collision.spheres[6], 0, Vec3d(0.0, 0.0, -2.0), 3.0f));
    CHECK(CollisionTestSphere(collision.spheres[7], 1, Vec3d(0.0, 0.0, 0.0), 1.0f));
    REQUIRE(collision.connections.Size() == 2);
    CHECK(collision.connections[0].sphere0 == 1);
    CHECK(collision.connections[0].sphere1 == 2);
    CHECK(collision.connections[1].sphere0 == 5);
    CHECK(collision.connections[1].sphere1 == 6);
    REQUIRE(collision.boxes.Size() == 1);
    CHECK(collision.boxes[0].bone == 0);
    CHECK(collision.boxes[0].localPosition == Vec3d(1.0, 1.0, 1.0));
    CHECK(collision.boxes[0].localRotation == Rotator<double>(0.0, 90.0, 0.0).ToQuaternion());
    CHECK(collision.boxes[0].halfExtents == Vec3d(1.0, 2.0, 3.0));

    // 다시 꺼내면 먼저 비운다.
    REQUIRE(ExtractClothCollision(*rig.asset, nullptr, Span<const Name>(bones, 2), 1.0, collision));
    CHECK(collision.spheres.Size() == 8);
    CHECK(collision.usedBones.Size() == 2);
}

// 캡슐 축(11.2.4절): 각 변환은 float 상수 UE_PI / 180.f를 넓힌 값이라 roll 90°의 cos는 double
// 상수의 6e-17이 아니라 π/2 − 90k(약 1.2e-8)다. 일반 회전은 float k와 (CR × SP) × CY 결합으로
// 시험이 따로 계산한 값과 bit가 같고(sin·cos는 deterministic — Python CRT sin과는 마지막 비트가
// 갈린다), double k로 계산한 값과는 다르다. 0 회전의 0 성분은 +0이다.
TEST(ClothCollisionData_UpAxis) {
    const double toRadians = static_cast<double>(cloth_solver::ClothCollisionDegreesToRadiansFloat);
    CHECK(toRadians != 3.14159265358979323846 / 180.0);
    const Vec3d roll = cloth_solver::ClothCollisionUpAxis(Rotator<double>(0.0, 0.0, 90.0));
    const double gap = 1.5707963267948966 - 90.0 * toRadians;
    CHECK(math::Abs(roll.z - gap) <= math::Abs(gap) * 1.0e-6);
    CHECK(math::Abs(gap) > 1.0e-9);
    CHECK(math::Abs(roll.y - 1.0) <= 2.3e-16);

    const Vec3d axis = cloth_solver::ClothCollisionUpAxis(Rotator<double>(30.0, 45.0, 60.0));
    const double angleScales[] = {toRadians, 3.14159265358979323846 / 180.0};
    Vec3d expected[2];
    for (usize index = 0; index < 2; ++index) {
        const double k = angleScales[index];
        const double sp = deterministic::Sin(30.0 * k);
        const double cp = deterministic::Cos(30.0 * k);
        const double sy = deterministic::Sin(45.0 * k);
        const double cy = deterministic::Cos(45.0 * k);
        const double sr = deterministic::Sin(60.0 * k);
        const double cr = deterministic::Cos(60.0 * k);
        expected[index] = Vec3d(-(((cr * sp) * cy) + sr * sy) + 0.0,
                                (cy * sr - (cr * sp) * sy) + 0.0, cr * cp + 0.0);
    }

    CHECK(platform::BitCast<uint64>(axis.x) == platform::BitCast<uint64>(expected[0].x));
    CHECK(platform::BitCast<uint64>(axis.y) == platform::BitCast<uint64>(expected[0].y));
    CHECK(platform::BitCast<uint64>(axis.z) == platform::BitCast<uint64>(expected[0].z));
    CHECK(!(axis.x == expected[1].x));

    const Vec3d up = cloth_solver::ClothCollisionUpAxis(Rotator<double>(0.0, 0.0, 0.0));
    CHECK(platform::BitCast<uint64>(up.x) == 0ull);
    CHECK(platform::BitCast<uint64>(up.y) == 0ull);
    CHECK(up.z == 1.0);
}

// 형상 목록(11.2.3절): 종류 경계, 순서(캡슐 → 홀로 선 구 → 상자, 두 연결이 쓰는 구도 한 번만 뺌),
// 배율 (2 × 1.5) × (1 / 4) = 0.75, 상자 위치에는 배율 없음, 범위 밖 body·없는 뼈는 −1.
TEST(ClothCollisionData_Shapes) {
    SystemAllocator allocator;
    ClothCollisionData collision(allocator);
    collision.rootBoneScale = 1.5;
    REQUIRE(collision.usedBones.TryPushBack(3));
    REQUIRE(collision.usedBones.TryPushBack(-1));
    // 구 0–1: 반축 길이² = 0.75² × 9.9e-5² < 1e-8f → 구. 0·2: 1.5e-4 → 반경 같음 → 캡슐.
    // 0·3: 반경 차 ≥ 1e-4f → 테이퍼드. 4·5: 홀로 선 구(5는 범위 밖 body).
    const ClothCollisionSphere spheres[] = {
        CollisionTestMakeSphere(0, Vec3d(0.0, 0.0, 0.0), 1.0f),
        CollisionTestMakeSphere(0, Vec3d(0.0, 0.0, 2.0 * 9.9e-5 / 0.75), 1.0f),
        CollisionTestMakeSphere(0, Vec3d(0.0, 0.0, 2.0 * 1.5e-4 / 0.75), 1.0f),
        CollisionTestMakeSphere(0, Vec3d(0.0, 3.0, 0.0), 2.0f),
        CollisionTestMakeSphere(1, Vec3d(1.0, 2.0, 3.0), 2.0f),
        CollisionTestMakeSphere(7, Vec3d(4.0, 0.0, 0.0), 1.0f)};
    for (const ClothCollisionSphere& sphere : spheres) {
        REQUIRE(collision.spheres.TryPushBack(sphere));
    }

    REQUIRE(collision.connections.TryPushBack(CollisionTestMakeConnection(0, 1)));
    REQUIRE(collision.connections.TryPushBack(CollisionTestMakeConnection(0, 2)));
    REQUIRE(collision.connections.TryPushBack(CollisionTestMakeConnection(0, 3)));
    ClothCollisionBox box;
    box.bone = 0;
    box.localPosition = Vec3d(1.0, 2.0, 3.0);
    box.localRotation = Quatd(0.0, 0.0, 0.6, 0.8);
    box.halfExtents = Vec3d(4.0, 8.0, 12.0);
    REQUIRE(collision.boxes.TryPushBack(box));

    Array<ClothCollisionShape> shapes(allocator);
    Array<cloth_convex::ClothConvexFaces> convexes(allocator);
    REQUIRE(cloth_solver::BuildClothCollisionShapes(collision, Vec3d(2.0, 2.0, 2.0), 4.0, shapes,
                                                    convexes));
    REQUIRE(shapes.Size() == 6);
    CHECK(shapes[0].kind == ClothCollisionShapeKind::Sphere);
    CHECK(shapes[0].radius0 == 0.75);
    CHECK(shapes[0].bone == 3);
    CHECK(shapes[1].kind == ClothCollisionShapeKind::Capsule);
    CHECK(shapes[1].point0 == Vec3d(0.0, 0.0, 0.0));
    CHECK(shapes[1].point1 == Vec3d(0.0, 0.0, 2.0 * 1.5e-4 / 0.75) * 0.75);
    CHECK(shapes[2].kind == ClothCollisionShapeKind::TaperedCapsule);
    CHECK(shapes[2].radius0 == 0.75);
    CHECK(shapes[2].radius1 == 1.5);
    CHECK(shapes[3].kind == ClothCollisionShapeKind::Sphere);
    CHECK(shapes[3].point0 == Vec3d(0.75, 1.5, 2.25));
    CHECK(shapes[3].radius0 == 1.5);
    CHECK(shapes[3].bone == -1);
    CHECK(shapes[4].point0 == Vec3d(3.0, 0.0, 0.0));
    CHECK(shapes[4].bone == -1);
    CHECK(shapes[5].kind == ClothCollisionShapeKind::Box);
    CHECK(shapes[5].baseTranslation == Vec3(1.0f, 2.0f, 3.0f));
    CHECK(shapes[5].baseRotation == Quat(0.0f, 0.0f, 0.6f, 0.8f));
    CHECK(shapes[5].point0 == Vec3d(-3.0, -6.0, -9.0));
    CHECK(shapes[5].point1 == Vec3d(3.0, 6.0, 9.0));
    for (const ClothCollisionShape& shape : shapes) {
        if (shape.kind != ClothCollisionShapeKind::Box) {
            CHECK(shape.baseTranslation == Vec3(0.0f, 0.0f, 0.0f));
            CHECK(shape.baseRotation == Quat::Identity());
        }
    }
}

// 반경 차 경계(11.2.3절): 1e-4f 바로 아래는 캡슐, 위는 테이퍼드다(배율 1).
TEST(ClothCollisionData_RadiusThreshold) {
    SystemAllocator allocator;
    const float radii[] = {1.00009f, 1.00011f};
    const ClothCollisionShapeKind kinds[] = {ClothCollisionShapeKind::Capsule,
                                             ClothCollisionShapeKind::TaperedCapsule};
    for (usize index = 0; index < 2; ++index) {
        ClothCollisionData collision(allocator);
        REQUIRE(collision.usedBones.TryPushBack(0));
        REQUIRE(
            collision.spheres.TryPushBack(CollisionTestMakeSphere(0, Vec3d(0.0, 0.0, 0.0), 1.0f)));
        REQUIRE(collision.spheres.TryPushBack(
            CollisionTestMakeSphere(0, Vec3d(0.0, 0.0, 10.0), radii[index])));
        REQUIRE(collision.connections.TryPushBack(CollisionTestMakeConnection(1, 0)));
        Array<ClothCollisionShape> shapes(allocator);
        Array<cloth_convex::ClothConvexFaces> convexes(allocator);
        REQUIRE(cloth_solver::BuildClothCollisionShapes(collision, Vec3d(1.0, 1.0, 1.0), 1.0,
                                                        shapes, convexes));
        REQUIRE(shapes.Size() == 1);
        CHECK(shapes[0].kind == kinds[index]);
        CHECK(shapes[0].point0 == Vec3d(0.0, 0.0, 10.0));
        CHECK(shapes[0].point1 == Vec3d(0.0, 0.0, 0.0));
    }
}

// 비균등 scale(11.2.3절): 축 차이가 1e-4f를 넘으면 Warning 한 번, 배율은 X다. 같으면 없다.
TEST(ClothCollisionData_NonUniformScaleWarning) {
    CollisionLogs logs;
    SystemAllocator allocator;
    ClothCollisionData collision(allocator);
    REQUIRE(collision.spheres.TryPushBack(CollisionTestMakeSphere(0, Vec3d(1.0, 0.0, 0.0), 1.0f)));
    Array<ClothCollisionShape> shapes(allocator);
    Array<cloth_convex::ClothConvexFaces> convexes(allocator);
    REQUIRE(cloth_solver::BuildClothCollisionShapes(collision, Vec3d(2.0, 2.00005, 2.0), 1.0,
                                                    shapes, convexes));
    CHECK(logs.Count(LogLevel::Warning, CollisionTestScaleWarning) == 0);
    REQUIRE(cloth_solver::BuildClothCollisionShapes(collision, Vec3d(2.0, 2.0, 3.0), 1.0, shapes,
                                                    convexes));
    CHECK(logs.Count(LogLevel::Warning, CollisionTestScaleWarning) == 1);
    REQUIRE(shapes.Size() == 1);
    CHECK(shapes[0].point0 == Vec3d(2.0, 0.0, 0.0));
    CHECK(shapes[0].radius0 == 2.0);
}

// AddCloth 연결 검사(11.2.3절): 범위 밖·같은 구·다른 body는 InvalidArgument이고 천을 더하지 않는다.
TEST(ClothCollisionData_AddClothValidation) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(data.usedBoneIndices.TryPushBack(0));
    auto lod = data.lods.TryEmplaceBack(allocator);
    REQUIRE(lod);
    ClothSimMesh& mesh = lod.Value()->simMesh;
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 1.0f, 0.0f)};
    const uint32 indices[] = {0, 1, 2};
    REQUIRE(mesh.positions.TryAppend(Span<const Vec3>(positions, 3)));
    REQUIRE(mesh.indices.TryAppend(Span<const uint32>(indices, 3)));
    for (usize i = 0; i < 3; ++i) {
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        REQUIRE(mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)));
        REQUIRE(mesh.boneData.TryPushBack(bones));
    }

    const Mat4 boneMatrices[] = {Mat4::Identity()};
    ClothSolverFrame frame;
    frame.boneMatrices = Span<const Mat4>(boneMatrices, 1);

    const ClothCollisionConnection bad[] = {CollisionTestMakeConnection(0, 2),
                                            CollisionTestMakeConnection(1, 1),
                                            CollisionTestMakeConnection(0, 1)};
    for (const ClothCollisionConnection& connection : bad) {
        ClothCollisionData collision(allocator);
        REQUIRE(collision.spheres.TryPushBack(CollisionTestMakeSphere(0, Vec3d(), 1.0f)));
        REQUIRE(collision.spheres.TryPushBack(CollisionTestMakeSphere(1, Vec3d(), 1.0f)));
        REQUIRE(collision.connections.TryPushBack(connection));
        ClothSolver solver(allocator);
        CHECK(solver.AddCloth(data, frame, &collision).Error() == ErrorCode::InvalidArgument);
        CHECK(solver.ClothCount() == 0);
    }

    ClothCollisionData good(allocator);
    REQUIRE(good.usedBones.TryPushBack(0));
    REQUIRE(good.spheres.TryPushBack(CollisionTestMakeSphere(0, Vec3d(1.0, 0.0, 0.0), 1.0f)));
    REQUIRE(good.spheres.TryPushBack(CollisionTestMakeSphere(0, Vec3d(3.0, 0.0, 0.0), 1.0f)));
    REQUIRE(good.connections.TryPushBack(CollisionTestMakeConnection(0, 1)));
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame, &good));
    const ClothSolverState& state = ClothSolverTestAccess::State(solver);
    REQUIRE(state.cloths[0].collisionShapes.Size() == 1);
    CHECK(state.cloths[0].collisionShapes[0].kind == ClothCollisionShapeKind::Capsule);
    CHECK(state.cloths[0].collisionShapes[0].bone == 0);
}

// 배율 결합(11.2.3절): (X × root) × (1 / s)다. (1.1 × 1.3) × (1 / 3)은 …82이고 X × (root × (1 /
// s))나 (X × root) / s는 …83이다(Python double).
TEST(ClothCollisionData_ScaleOrder) {
    SystemAllocator allocator;
    ClothCollisionData collision(allocator);
    collision.rootBoneScale = 1.3;
    REQUIRE(collision.spheres.TryPushBack(CollisionTestMakeSphere(0, Vec3d(1.0, 0.0, 0.0), 1.0f)));
    Array<ClothCollisionShape> shapes(allocator);
    Array<cloth_convex::ClothConvexFaces> convexes(allocator);
    REQUIRE(cloth_solver::BuildClothCollisionShapes(collision, Vec3d(1.1, 1.1, 1.1), 3.0, shapes,
                                                    convexes));
    REQUIRE(shapes.Size() == 1);
    CHECK(platform::BitCast<uint64>(shapes[0].point0.x) == 0x3FDE81B4E81B4E82ull);
    CHECK(platform::BitCast<uint64>(shapes[0].radius0) == 0x3FDE81B4E81B4E82ull);
}

// 넓힌 문턱(11.2.3절): 반축 길이²가 (double)1e-8f 이상 1e-8 미만이면 캡슐이다(double 1e-8 문턱이면
// 구). 끝점은 중심 ∓ 반축이라 X0 = 0.1이면 P0 = 0.09999999999999998이다(X0 그대로가 아니다).
TEST(ClothCollisionData_WidenedAxisThreshold) {
    SystemAllocator allocator;
    // 9.999999984806323e-05² = 9.999999969612647e-09(Python double).
    const double halfAxis = platform::BitCast<double>(0x3F1A36E2EA713262ull);
    const double ends[][2] = {{0.0, 2.0 * halfAxis}, {0.1, 0.7}};
    const double expected[][2] = {{0.0, 2.0 * halfAxis},
                                  {platform::BitCast<double>(0x3FB9999999999998ull), 0.7}};
    for (usize index = 0; index < 2; ++index) {
        ClothCollisionData collision(allocator);
        REQUIRE(collision.spheres.TryPushBack(
            CollisionTestMakeSphere(0, Vec3d(ends[index][0], 0.0, 0.0), 1.0f)));
        REQUIRE(collision.spheres.TryPushBack(
            CollisionTestMakeSphere(0, Vec3d(ends[index][1], 0.0, 0.0), 1.0f)));
        REQUIRE(collision.connections.TryPushBack(CollisionTestMakeConnection(0, 1)));
        Array<ClothCollisionShape> shapes(allocator);
        Array<cloth_convex::ClothConvexFaces> convexes(allocator);
        REQUIRE(cloth_solver::BuildClothCollisionShapes(collision, Vec3d(1.0, 1.0, 1.0), 1.0,
                                                        shapes, convexes));
        REQUIRE(shapes.Size() == 1);
        CHECK(shapes[0].kind == ClothCollisionShapeKind::Capsule);
        CHECK(shapes[0].point0.x == expected[index][0]);
        CHECK(shapes[0].point1.x == expected[index][1]);
    }

    CHECK(halfAxis * halfAxis < 1.0e-8);
    CHECK(!(platform::BitCast<double>(0x3FB9999999999998ull) == 0.1));
}

// 넓힌 반경 문턱(11.2.3절): 반경 0과 1e-4f의 차는 (double)1e-4f와 같아 테이퍼드다.
TEST(ClothCollisionData_WidenedRadiusThreshold) {
    SystemAllocator allocator;
    ClothCollisionData collision(allocator);
    REQUIRE(collision.spheres.TryPushBack(CollisionTestMakeSphere(0, Vec3d(0.0, 0.0, 0.0), 0.0f)));
    REQUIRE(
        collision.spheres.TryPushBack(CollisionTestMakeSphere(0, Vec3d(0.0, 0.0, 1.0), 1.0e-4f)));
    REQUIRE(collision.connections.TryPushBack(CollisionTestMakeConnection(0, 1)));
    Array<ClothCollisionShape> shapes(allocator);
    Array<cloth_convex::ClothConvexFaces> convexes(allocator);
    REQUIRE(cloth_solver::BuildClothCollisionShapes(collision, Vec3d(1.0, 1.0, 1.0), 1.0, shapes,
                                                    convexes));
    REQUIRE(shapes.Size() == 1);
    CHECK(shapes[0].kind == ClothCollisionShapeKind::TaperedCapsule);
    CHECK(static_cast<double>(1.0e-4f) < 1.0e-4);
}

// 상자 크기는 float로 좁힌 뒤 반으로 나눈다(UE FKBoxElem X·Y·Z — 11.2.2절).
TEST(ClothCollisionData_BoxSizeFloat) {
    CollisionAssetRig rig(0xC105A002u);
    REQUIRE(rig.asset != nullptr);
    const int32 body = rig.AddBody("pelvis", [](SimpleCollision& geometry) noexcept {
        CollisionBox box;
        box.size = Vec3d(0.1, 2.0, 4.0);
        return geometry.boxes.TryPushBack(box).IsOk();
    });
    REQUIRE(body == 0);
    const Name bones[] = {rig.Intern("pelvis")};
    SystemAllocator allocator;
    ClothCollisionData collision(allocator);
    REQUIRE(ExtractClothCollision(*rig.asset, nullptr, Span<const Name>(bones, 1), 1.0, collision));
    REQUIRE(collision.boxes.Size() == 1);
    CHECK(collision.boxes[0].halfExtents.x == static_cast<double>(0.1f) * 0.5);
    CHECK(!(collision.boxes[0].halfExtents.x == 0.05));
    CHECK(collision.boxes[0].halfExtents.y == 1.0);
}

} // namespace cloth_collision_data_tests_file
