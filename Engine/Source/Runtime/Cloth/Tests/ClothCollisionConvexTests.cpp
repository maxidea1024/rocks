#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothCollisionData.h>
#include <Cloth/ClothCollisionExtract.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothConvexBuilder.h"
#include "../Private/ClothSolverInternal.h"
#include "../Private/ClothSolverTestAccess.h"

#include <string.h>

// 천 convex 충돌 CX5d3 시험이다(Docs/Design/ClothSimulation 11.5.11절): physics asset convex
// 추출(원소 transform 포함), 형상 목록 차례·배율·무효 convex 단위 구, 평면 없는 convex, 거리 식
// 네 경우, 규칙 한 Step 뒤 convex 밖.
using namespace rocks;

namespace cloth_collision_convex_tests_file {

namespace {

constexpr usize ConvexCaseFaceCount = 6;
constexpr uint32 ConvexCaseFaceVertices = 4;
constexpr usize ConvexCaseCornerCount = 8;
// 상자 면 차례 +X·−X·+Y·−Y·+Z·−Z의 정점 번호다(점 번호 bit 0·1·2 = x·y·z 큰 쪽).
const int32 ConvexCaseFaceIndices[] = {1, 3, 7, 5, 0, 4, 6, 2, 2, 6, 7, 3,
                                       0, 1, 5, 4, 4, 5, 7, 6, 0, 2, 3, 1};
const Vec3d ConvexCaseNormals[] = {Vec3d(1.0, 0.0, 0.0), Vec3d(-1.0, 0.0, 0.0),
                                   Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, -1.0, 0.0),
                                   Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 0.0, -1.0)};
constexpr float ConvexCaseDelta = 1.0f / 60.0f;
const Vec3 ConvexCaseTriangle[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(11.0f, 2.0f, 3.0f),
                                   Vec3(1.0f, 12.0f, 3.0f)};
const uint32 ConvexCaseTriangleIndices[] = {0, 1, 2};
const float ConvexCaseFree[] = {10000.0f, 10000.0f, 10000.0f};
const Mat4 ConvexCaseBoneMatrices[] = {Mat4::Identity()};
const Transform3f ConvexCaseBones[] = {Transform3f::Identity()};

// 축 정렬 상자 모양 convex 원천이다(면 w = 첫 정점·법선).
bool ConvexCaseBox(const Vec3d& low, const Vec3d& high, int32 bone,
                   ClothCollisionConvex& out) noexcept {
    out.bone = bone;
    for (usize index = 0; index < ConvexCaseCornerCount; ++index) {
        const Vec3d point((index & 1) != 0 ? high.x : low.x, (index & 2) != 0 ? high.y : low.y,
                          (index & 4) != 0 ? high.z : low.z);
        if (!out.surfacePoints.TryPushBack(point)) {
            return false;
        }
    }

    for (usize face = 0; face < ConvexCaseFaceCount; ++face) {
        const usize first = face * ConvexCaseFaceVertices;
        ClothCollisionConvexFace value;
        value.normal = ConvexCaseNormals[face];
        value.w =
            Dot(out.surfacePoints[static_cast<usize>(ConvexCaseFaceIndices[first])], value.normal);
        value.firstIndex = static_cast<uint32>(first);
        value.indexCount = ConvexCaseFaceVertices;
        if (!out.faceIndices.TryAppend(
                Span<const int32>(ConvexCaseFaceIndices + first, ConvexCaseFaceVertices)) ||
            !out.faces.TryPushBack(value)) {
            return false;
        }
    }

    return true;
}

bool ConvexCaseAddBox(ClothCollisionData& collision, const Vec3d& low, const Vec3d& high,
                      int32 bone) noexcept {
    auto convex = collision.convexes.TryEmplaceBack(collision.convexes.GetAllocator());
    return convex && ConvexCaseBox(low, high, bone, *convex.Value());
}

Vec3 ConvexCaseNarrow(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

bool ConvexCaseSameDouble(double a, double b) noexcept {
    return platform::BitCast<uint64>(a) == platform::BitCast<uint64>(b);
}

bool ConvexCaseSameVec(const Vec3& a, const Vec3& b) noexcept {
    return platform::BitCast<uint32>(a.x) == platform::BitCast<uint32>(b.x) &&
           platform::BitCast<uint32>(a.y) == platform::BitCast<uint32>(b.y) &&
           platform::BitCast<uint32>(a.z) == platform::BitCast<uint32>(b.z);
}

bool ConvexCaseSameDoubles(const Vec3d& a, const Vec3d& b) noexcept {
    return ConvexCaseSameDouble(a.x, b.x) && ConvexCaseSameDouble(a.y, b.y) &&
           ConvexCaseSameDouble(a.z, b.z);
}

// 형상 하나의 거리 식이다(convex면 그 convex를 넘긴다).
double ConvexCasePhi(const ClothCollisionShape& shape,
                     const Array<cloth_convex::ClothConvexFaces>& convexes, const Vec3d& point,
                     Vec3d& normal) noexcept {
    const cloth_convex::ClothConvexFaces* convex =
        shape.convex >= 0 ? &convexes[static_cast<usize>(shape.convex)] : nullptr;
    return cloth_solver::ClothCollisionPhi(shape, point, normal, convex);
}

// 동적 삼각형 하나인 천이다(기준 본 0 — 규칙 시험과 같은 차림).
bool ConvexCaseCloth(ClothingData& data, Allocator& allocator) noexcept {
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(ConvexCaseTriangle, 3)) ||
        !mesh.indices.TryAppend(Span<const uint32>(ConvexCaseTriangleIndices, 3))) {
        return false;
    }

    for (usize i = 0; i < 3; ++i) {
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        if (!mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
            !mesh.boneData.TryPushBack(bones)) {
            return false;
        }
    }

    auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!weights) {
        return false;
    }

    weights.Value()->target = ClothWeightTarget::MaxDistance;
    return static_cast<bool>(
        weights.Value()->values.TryAppend(Span<const float>(ConvexCaseFree, 3)));
}

// 입자 하나·형상 하나로 제품 규칙을 한 번 부른다(형상 기준 변환은 단위).
bool ConvexCaseApply(const Vec3& point, const ClothCollisionShape& shape,
                     cloth_convex::ClothConvexFaces& convex, float thickness, float friction,
                     Vec3& out) noexcept {
    SystemAllocator allocator;
    ClothSolverState state(allocator);
    if (!state.p.TryPushBack(point) || !state.x.TryPushBack(point) ||
        !state.invM.TryPushBack(1.0f)) {
        return false;
    }

    ClothSolverCloth cloth(allocator);
    ClothCollisionParticles& particles = cloth.collisionParticles;
    if (!cloth.collisionShapes.TryPushBack(shape) ||
        !cloth.collisionConvexes.TryPushBack(Move(convex)) ||
        !particles.x.TryPushBack(Vec3(0.0f, 0.0f, 0.0f)) ||
        !particles.r.TryPushBack(Quat::Identity()) ||
        !particles.v.TryPushBack(Vec3(0.0f, 0.0f, 0.0f)) ||
        !particles.w.TryPushBack(Vec3(0.0f, 0.0f, 0.0f))) {
        return false;
    }

    ClothSolverLod lod(allocator);
    lod.offset = 0;
    lod.count = 1;
    cloth_solver::ApplyClothCollisions(state, cloth, lod, ConvexCaseDelta, thickness, friction);
    out = state.p[0];
    return true;
}

// Cloth 범주 Warning template을 센다.
class ConvexCaseLogCapture final : public RuntimeLogSink {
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
struct ConvexCaseLogs {
    ConvexCaseLogs() noexcept : logs(allocator, MakeConfig()) {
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
    ConvexCaseLogCapture capture;
    LogSystem logs;
    LogInstallScope installed{logs};
};

// 시험 패키지 하나와 그 안의 physics asset이다(천 충돌 꺼내기 시험과 같은 차림).
struct ConvexCaseRig {
    explicit ConvexCaseRig(uint64 id) noexcept {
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

constexpr const char* ConvexCaseReplaceWarning =
    "Replacing invalid convex collision by a default unit sphere.";
// float 4.5 근처 한 ulp(2^-21)다.
constexpr float ConvexCaseUlp = 4.76837158203125e-7f;

} // namespace

// 형상 목록(11.5.9절): 구 → convex → 상자 차례, convex 번호·뼈, 평면 점 = n × w, 점은 float.
TEST(ClothCollisionConvex_ShapeOrder) {
    SystemAllocator allocator;
    ClothCollisionData collision(allocator);
    REQUIRE(collision.usedBones.TryPushBack(4));
    ClothCollisionSphere sphere;
    sphere.bone = 0;
    sphere.localPosition = Vec3d(0.0, 0.0, 20.0);
    sphere.radius = 2.0f;
    REQUIRE(collision.spheres.TryPushBack(sphere));
    ClothCollisionBox box;
    box.bone = 0;
    box.localPosition = Vec3d(0.0, 0.0, -20.0);
    box.halfExtents = Vec3d(1.0, 1.0, 1.0);
    REQUIRE(collision.boxes.TryPushBack(box));
    REQUIRE(ConvexCaseAddBox(collision, Vec3d(-1.0, -2.0, -3.0), Vec3d(4.0, 5.0, 6.0), 0));
    Array<ClothCollisionShape> shapes(allocator);
    Array<cloth_convex::ClothConvexFaces> convexes(allocator);
    REQUIRE(cloth_solver::BuildClothCollisionShapes(collision, Vec3d(1.0, 1.0, 1.0), 1.0, shapes,
                                                    convexes));
    REQUIRE(shapes.Size() == 3);
    REQUIRE(convexes.Size() == 1);
    CHECK(shapes[0].kind == ClothCollisionShapeKind::Sphere && shapes[0].convex == -1);
    CHECK(shapes[1].kind == ClothCollisionShapeKind::Convex && shapes[1].convex == 0);
    CHECK(shapes[1].bone == 4);
    CHECK(ConvexCaseSameVec(shapes[1].baseTranslation, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(shapes[2].kind == ClothCollisionShapeKind::Box && shapes[2].convex == -1);
    const cloth_convex::ClothConvexFaces& faces = convexes[0];
    REQUIRE(faces.planes.Size() == ConvexCaseFaceCount);
    REQUIRE(faces.faces.Size() == ConvexCaseFaceCount);
    REQUIRE(faces.vertices.Size() == ConvexCaseCornerCount);
    const Vec3 points[] = {Vec3(4.0f, 0.0f, 0.0f), Vec3(-1.0f, 0.0f, 0.0f),
                           Vec3(0.0f, 5.0f, 0.0f), Vec3(0.0f, -2.0f, 0.0f),
                           Vec3(0.0f, 0.0f, 6.0f), Vec3(0.0f, 0.0f, -3.0f)};
    for (usize face = 0; face < ConvexCaseFaceCount; ++face) {
        const cloth_convex::ClothConvexPlane& plane = faces.planes[face];
        CHECK(ConvexCaseSameVec(plane.normal, ConvexCaseNarrow(ConvexCaseNormals[face])));
        CHECK(plane.point.x == points[face].x && plane.point.y == points[face].y &&
              plane.point.z == points[face].z);
        REQUIRE(faces.faces[face].Size() == ConvexCaseFaceVertices);
        for (usize index = 0; index < ConvexCaseFaceVertices; ++index) {
            CHECK(faces.faces[face][index] ==
                  ConvexCaseFaceIndices[face * ConvexCaseFaceVertices + index]);
        }
    }

    const ClothCollisionConvex& source = collision.convexes[0];
    for (usize index = 0; index < ConvexCaseCornerCount; ++index) {
        CHECK(ConvexCaseSameVec(faces.vertices[index],
                                ConvexCaseNarrow(source.surfacePoints[index])));
    }
}

// 배율(11.5.9절): 평면 점만 float(배율)을 곱하고 표면 점은 그대로다. 단위가 아닌 평면 법선은
// UE FPlane::Normalize처럼 법선과 w를 같이 나눈다.
TEST(ClothCollisionConvex_ScalePlanesOnly) {
    SystemAllocator allocator;
    ClothCollisionData collision(allocator);
    REQUIRE(ConvexCaseAddBox(collision, Vec3d(-1.0, -2.0, -3.0), Vec3d(4.0, 5.0, 6.0), -1));
    ClothCollisionConvexFace& first = collision.convexes[0].faces[0];
    first.normal = Vec3d(2.0, 0.0, 0.0);
    first.w = 8.0;
    Array<ClothCollisionShape> shapes(allocator);
    Array<cloth_convex::ClothConvexFaces> convexes(allocator);
    REQUIRE(cloth_solver::BuildClothCollisionShapes(collision, Vec3d(2.0, 2.0, 2.0), 1.0, shapes,
                                                    convexes));
    REQUIRE(shapes.Size() == 1 && convexes.Size() == 1);
    CHECK(shapes[0].kind == ClothCollisionShapeKind::Convex && shapes[0].bone == -1);
    const cloth_convex::ClothConvexFaces& faces = convexes[0];
    REQUIRE(faces.planes.Size() == ConvexCaseFaceCount);
    const Vec3 points[] = {Vec3(8.0f, 0.0f, 0.0f),  Vec3(-2.0f, 0.0f, 0.0f),
                           Vec3(0.0f, 10.0f, 0.0f), Vec3(0.0f, -4.0f, 0.0f),
                           Vec3(0.0f, 0.0f, 12.0f), Vec3(0.0f, 0.0f, -6.0f)};
    for (usize face = 0; face < ConvexCaseFaceCount; ++face) {
        const cloth_convex::ClothConvexPlane& plane = faces.planes[face];
        CHECK(ConvexCaseSameVec(plane.normal, ConvexCaseNarrow(ConvexCaseNormals[face])));
        CHECK(plane.point.x == points[face].x && plane.point.y == points[face].y &&
              plane.point.z == points[face].z);
    }

    const ClothCollisionConvex& source = collision.convexes[0];
    REQUIRE(faces.vertices.Size() == ConvexCaseCornerCount);
    for (usize index = 0; index < ConvexCaseCornerCount; ++index) {
        CHECK(ConvexCaseSameVec(faces.vertices[index],
                                ConvexCaseNarrow(source.surfacePoints[index])));
    }

    // 배율 2의 convex 안 점 (5, 0, 0)은 평면만 커져 +X 평면(점 8) 안쪽이다.
    Vec3d normal;
    const double phi = ConvexCasePhi(shapes[0], convexes, Vec3d(5.0, 0.0, 0.0), normal);
    CHECK(phi == -3.0);
    CHECK(ConvexCaseSameDoubles(normal, Vec3d(1.0, 0.0, 0.0)));
}

// 무효 convex(11.5.9절): 점 3개·면 3개·0 법선·면 정점 없음·면 정점 번호 밖은 Warning 둘과 함께
// 중심 0·반경 1 구다(배율 2여도 배율 없음).
TEST(ClothCollisionConvex_InvalidUnitSphere) {
    ConvexCaseLogs logs;
    SystemAllocator allocator;
    ClothCollisionData collision(allocator);
    constexpr usize CaseCount = 5;
    for (usize index = 0; index < CaseCount; ++index) {
        REQUIRE(ConvexCaseAddBox(collision, Vec3d(-1.0, -1.0, -1.0), Vec3d(1.0, 1.0, 1.0), -1));
    }

    ClothCollisionConvex& fewPoints = collision.convexes[0];
    REQUIRE(fewPoints.surfacePoints.TryResize(3));
    ClothCollisionConvex& fewFaces = collision.convexes[1];
    REQUIRE(fewFaces.faces.TryResize(3));
    collision.convexes[2].faces[4].normal = Vec3d(0.0, 0.0, 0.0);
    collision.convexes[3].faces[2].indexCount = 0;
    collision.convexes[4].faceIndices[21] = static_cast<int32>(ConvexCaseCornerCount);
    Array<ClothCollisionShape> shapes(allocator);
    Array<cloth_convex::ClothConvexFaces> convexes(allocator);
    REQUIRE(cloth_solver::BuildClothCollisionShapes(collision, Vec3d(2.0, 2.0, 2.0), 1.0, shapes,
                                                    convexes));
    REQUIRE(shapes.Size() == CaseCount);
    CHECK(convexes.Size() == 0);
    for (const ClothCollisionShape& shape : shapes) {
        CHECK(shape.kind == ClothCollisionShapeKind::Sphere && shape.convex == -1);
        CHECK(ConvexCaseSameDoubles(shape.point0, Vec3d(0.0, 0.0, 0.0)));
        CHECK(shape.radius0 == 1.0 && shape.radiusf0 == 1.0f);
    }

    CHECK(logs.Count(LogLevel::Warning, ConvexCaseReplaceWarning) == CaseCount);
    CHECK(logs.Count(LogLevel::Warning, "Invalid convex collision: not enough surface points.") ==
          1);
    CHECK(logs.Count(LogLevel::Warning, "Invalid convex collision: not enough faces.") == 1);
    CHECK(logs.Count(LogLevel::Warning, "Invalid convex collision: bad plane normal.") == 1);
    CHECK(logs.Count(LogLevel::Warning,
                     "Invalid convex collision: no face indices, this asset might be using a "
                     "deprecated Apex collision shape.") == 1);
    CHECK(logs.Count(LogLevel::Warning, "Invalid convex collision: bad face indices.") == 1);
}

// 평면 없는 convex(11.5.10절): φ = FLT_MAX라 규칙이 입자를 움직이지 않는다.
TEST(ClothCollisionConvex_NoPlanes) {
    SystemAllocator allocator;
    ClothCollisionShape shape;
    shape.kind = ClothCollisionShapeKind::Convex;
    shape.convex = 0;
    Array<cloth_convex::ClothConvexFaces> convexes(allocator);
    REQUIRE(convexes.TryEmplaceBack(allocator));
    Vec3d normal(7.0, 7.0, 7.0);
    const double phi = ConvexCasePhi(shape, convexes, Vec3d(0.0, 0.0, 0.0), normal);
    CHECK(ConvexCaseSameDouble(phi, static_cast<double>(NumericLimits<float>::Max())));
    Vec3 moved;
    REQUIRE(ConvexCaseApply(Vec3(0.0f, 0.0f, 0.0f), shape, convexes[0], 1.0f, 0.5f, moved));
    CHECK(ConvexCaseSameVec(moved, Vec3(0.0f, 0.0f, 0.0f)));
}

// 거리 식(11.5.10절): 안쪽은 가장 덜 깊은 평면, 면 위는 평면 투영, 모서리·꼭짓점 밖은 부채꼴
// 삼각형 선분 최근접점이다.
TEST(ClothCollisionConvex_Phi) {
    SystemAllocator allocator;
    ClothCollisionData collision(allocator);
    REQUIRE(ConvexCaseAddBox(collision, Vec3d(-1.0, -1.0, -1.0), Vec3d(1.0, 1.0, 1.0), -1));
    Array<ClothCollisionShape> shapes(allocator);
    Array<cloth_convex::ClothConvexFaces> convexes(allocator);
    REQUIRE(cloth_solver::BuildClothCollisionShapes(collision, Vec3d(1.0, 1.0, 1.0), 1.0, shapes,
                                                    convexes));
    REQUIRE(shapes.Size() == 1 && shapes[0].kind == ClothCollisionShapeKind::Convex);
    const ClothCollisionShape& shape = shapes[0];
    Vec3d normal;

    // 안쪽: +X(−0.5)가 +Y(−0.8)보다 덜 깊다.
    CHECK(ConvexCasePhi(shape, convexes, Vec3d(0.5, 0.2, 0.0), normal) == -0.5);
    CHECK(ConvexCaseSameDoubles(normal, Vec3d(1.0, 0.0, 0.0)));
    CHECK(ConvexCasePhi(shape, convexes, Vec3d(0.25, 0.75, 0.0), normal) == -0.25);
    CHECK(ConvexCaseSameDoubles(normal, Vec3d(0.0, 1.0, 0.0)));

    // 면 위: 투영 (1, 0.25, 0.5)가 면 안이다.
    CHECK(ConvexCasePhi(shape, convexes, Vec3d(3.0, 0.25, 0.5), normal) == 2.0);
    CHECK(ConvexCaseSameDoubles(normal, Vec3d(1.0, 0.0, 0.0)));

    // 모서리 밖: +X·+Y가 같은 거리라 앞 평면(+X)의 면에서 모서리 점 (1, 1, 0.5)이다.
    const double edge = math::Sqrt(2.0);
    CHECK(ConvexCaseSameDouble(ConvexCasePhi(shape, convexes, Vec3d(2.0, 2.0, 0.5), normal), edge));
    CHECK(ConvexCaseSameDoubles(normal, Vec3d(1.0 / edge, 1.0 / edge, 0.0)));

    // 꼭짓점 밖: +Z 면에서 꼭짓점 (1, 1, 1)이다.
    const double corner = math::Sqrt(14.0);
    CHECK(
        ConvexCaseSameDouble(ConvexCasePhi(shape, convexes, Vec3d(2.0, 3.0, 4.0), normal), corner));
    CHECK(ConvexCaseSameDoubles(normal, Vec3d(1.0 / corner, 2.0 / corner, 3.0 / corner)));

    // 규칙 한 번: 안쪽 입자는 +X 평면 밖 두께 자리로 나간다.
    Vec3 moved;
    REQUIRE(ConvexCaseApply(Vec3(0.5f, 0.2f, 0.0f), shape, convexes[0], 1.0f, 0.0f, moved));
    CHECK(ConvexCaseSameVec(moved, Vec3(2.0f, 0.2f, 0.0f)));
}

// 규칙 한 Step(11.5.11절): convex 안 0.5에서 시작한 천이 한 Step 뒤 convex 밖 두께 자리다.
TEST(ClothCollisionConvex_RuleStep) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ConvexCaseCloth(data, allocator));
    ClothCollisionData collision(allocator);
    REQUIRE(collision.usedBones.TryPushBack(-1));
    REQUIRE(ConvexCaseAddBox(collision, Vec3d(-50.0, -50.0, -20.0), Vec3d(50.0, 50.0, 3.5), 0));
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = ConvexCaseDelta;
    frame.boneMatrices = Span<const Mat4>(ConvexCaseBoneMatrices, 1);
    frame.boneTransforms = Span<const Transform3f>(ConvexCaseBones, 1);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame, &collision));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    const ClothSolverState& state = ClothSolverTestAccess::State(solver);
    const ClothSolverCloth& cloth = state.cloths[0];
    REQUIRE(cloth.collisionShapes.Size() == 1 && cloth.collisionConvexes.Size() == 1);
    REQUIRE(cloth.collisionShapes[0].kind == ClothCollisionShapeKind::Convex);
    const float thickness = data.config.collisionThickness;
    for (uint32 i = 0; i < 3; ++i) {
        const Vec3 point = solver.Positions(0)[i];
        const Vec3 local =
            cloth.collisionParticles.r[0].UnrotateVector(point - cloth.collisionParticles.x[0]);
        Vec3d normal;
        const auto phi = static_cast<float>(cloth_solver::ClothCollisionPhi(
            cloth.collisionShapes[0],
            Vec3d(static_cast<double>(local.x), static_cast<double>(local.y),
                  static_cast<double>(local.z)),
            normal, &cloth.collisionConvexes[0]));
        CHECK(phi >= thickness - ConvexCaseUlp);
        CHECK(phi < thickness + 1.0e-3f);
    }
}

// 꺼내기(11.5.8절): package bulk의 convex 점에 원소 transform을 적용해 Chaos 면으로 만들고, 같은
// body의 구 뒤·상자 앞 차례로 형상이 된다.
TEST(ClothCollisionConvex_Extract) {
    ConvexCaseRig rig(0xC105D301u);
    REQUIRE(rig.asset != nullptr);
    ObjectRegistry& registry = *rig.env.source;
    MemoryBulkSource bulk(rig.env.allocator);
    const Vec3d corners[] = {
        Vec3d(-1.0, -1.0, -1.0), Vec3d(1.0, -1.0, -1.0), Vec3d(-1.0, 1.0, -1.0),
        Vec3d(1.0, 1.0, -1.0),   Vec3d(-1.0, -1.0, 1.0), Vec3d(1.0, -1.0, 1.0),
        Vec3d(-1.0, 1.0, 1.0),   Vec3d(1.0, 1.0, 1.0),   Vec3d(0.0, 0.0, 0.0)};
    constexpr usize InputCount = 9;
    const Transform element(Quatd::Identity(), Vec3d(10.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0));
    const int32 body = rig.AddBody("pelvis", [&](SimpleCollision& geometry) noexcept {
        ConvexGeometry hull(rig.env.allocator);
        CollisionConvex convex;
        convex.transform = element;
        CollisionSphere sphere;
        sphere.center = Vec3d(0.0, 0.0, 30.0);
        sphere.radius = 3.0f;
        CollisionBox box;
        box.center = Vec3d(0.0, 0.0, -30.0);
        return hull.vertices.TryAppend(Span<const Vec3d>(corners, InputCount)).IsOk() &&
               StoreConvexGeometry(hull, bulk, convex).IsOk() &&
               geometry.convexes.TryPushBack(convex).IsOk() &&
               geometry.spheres.TryPushBack(sphere).IsOk() &&
               geometry.boxes.TryPushBack(box).IsOk();
    });
    REQUIRE(body == 0);
    PackageWriteOptions options = asset_test::EditorOptions();
    options.bulkSource = &bulk;
    Array<uint8> files[1] = {asset_test::Write(rig.env.allocator, registry, rig.package, options)};
    REQUIRE(!files[0].IsEmpty());
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    REQUIRE(asset_test::LoadAll(rig.env, *rig.env.target, files, PackageKind::Editor, nullptr,
                                roots, handles));
    ObjectRegistry& target = *rig.env.target;
    auto found = target.FindObject(target.OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const PhysicsAsset* loaded = asset_test::Pointer<PhysicsAsset>(target, found.Value());
    const Package* loadedPackage = asset_test::Pointer<Package>(target, handles[0]);
    REQUIRE(loaded != nullptr && loadedPackage != nullptr);
    const Name bones[] = {rig.Intern("root"), rig.Intern("pelvis")};
    SystemAllocator allocator;
    ClothCollisionData collision(allocator);
    REQUIRE(
        ExtractClothCollision(*loaded, loadedPackage, Span<const Name>(bones, 2), 1.0, collision));
    REQUIRE(collision.usedBones.Size() == 1 && collision.usedBones[0] == 1);
    REQUIRE(collision.spheres.Size() == 1 && collision.boxes.Size() == 1);
    REQUIRE(collision.convexes.Size() == 1);
    const ClothCollisionConvex& convex = collision.convexes[0];
    CHECK(convex.bone == 0);

    // 기대 값: 원소 transform을 적용한 float 점의 Chaos 면(11.5.6–11.5.7절).
    Vec3 baked[InputCount];
    for (usize index = 0; index < InputCount; ++index) {
        baked[index] = ConvexCaseNarrow(element.TransformPoint(corners[index]));
    }

    cloth_convex::ClothConvexFaces expected(allocator);
    REQUIRE(cloth_convex::MakeClothConvexFaces(Span<const Vec3>(baked, InputCount), expected));
    REQUIRE(expected.planes.Size() == ConvexCaseFaceCount);
    REQUIRE(convex.faces.Size() == ConvexCaseFaceCount);
    REQUIRE(convex.surfacePoints.Size() == ConvexCaseCornerCount);
    REQUIRE(expected.vertices.Size() == ConvexCaseCornerCount);
    for (usize index = 0; index < ConvexCaseCornerCount; ++index) {
        const Vec3d& point = convex.surfacePoints[index];
        CHECK(ConvexCaseSameVec(ConvexCaseNarrow(point), expected.vertices[index]));
        CHECK(point.x == 8.0 || point.x == 12.0);
        CHECK(math::Abs(point.y) == 2.0 && math::Abs(point.z) == 2.0);
    }

    for (usize face = 0; face < ConvexCaseFaceCount; ++face) {
        const ClothCollisionConvexFace& value = convex.faces[face];
        const cloth_convex::ClothConvexPlane& plane = expected.planes[face];
        CHECK(ConvexCaseSameVec(ConvexCaseNarrow(value.normal), plane.normal));
        CHECK(ConvexCaseSameDouble(value.w, Dot(Vec3d(static_cast<double>(plane.point.x),
                                                      static_cast<double>(plane.point.y),
                                                      static_cast<double>(plane.point.z)),
                                                value.normal)));
        REQUIRE(value.indexCount == ConvexCaseFaceVertices);
        REQUIRE(expected.faces[face].Size() == ConvexCaseFaceVertices);
        for (uint32 index = 0; index < value.indexCount; ++index) {
            const int32 vertex = convex.faceIndices[value.firstIndex + index];
            CHECK(vertex == expected.faces[face][index]);
            CHECK(Dot(convex.surfacePoints[static_cast<usize>(vertex)], value.normal) == value.w);
        }
    }

    Array<ClothCollisionShape> shapes(allocator);
    Array<cloth_convex::ClothConvexFaces> convexes(allocator);
    REQUIRE(cloth_solver::BuildClothCollisionShapes(collision, Vec3d(1.0, 1.0, 1.0), 1.0, shapes,
                                                    convexes));
    REQUIRE(shapes.Size() == 3);
    CHECK(shapes[0].kind == ClothCollisionShapeKind::Sphere);
    CHECK(shapes[1].kind == ClothCollisionShapeKind::Convex && shapes[1].bone == 1);
    CHECK(shapes[2].kind == ClothCollisionShapeKind::Box);
}

} // namespace cloth_collision_convex_tests_file
