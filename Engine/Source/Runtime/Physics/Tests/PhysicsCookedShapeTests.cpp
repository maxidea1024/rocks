// Physics 모듈 PH6e3a 쿠킹 형상 시험이다(Docs/Design/PhysicsModule 7.1.30절, 계획 16.4절 cook —
// PC05): hull·삼각형 메시 쿠킹과 형식, 실행 중 형상과 같음, 쿠킹 형상만 있는 원소(Release의 hull·
// 메시), 형식 불일치 거부와 개발 구성 대체, 손상 byte 거부, 공유 키.
#include "../Private/JoltPhysicsScene.h"
#include "../Private/JoltRuntime.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/PhysicsShapeCook.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/TriangleMeshData.h>

namespace physics_cooked_shape_tests_file {

using namespace rocks;

namespace {

constexpr uint32 TestMaxBodies = 32;
constexpr uint32 TestMaxBodyPairs = 64;
constexpr uint32 TestMaxContactConstraints = 64;
constexpr uint32 TestTempAllocatorBytes = 1024u * 1024u;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;
// 실행 중 hull·메시 형상을 만드는 구성인지다(Release는 쿠킹 형상만 복원 — 7.1.30절 PH6e3a).
constexpr bool RuntimeShapes = ROCKS_BUILD_RELEASE == 0;

// hull: 반폭 10 정육면체(UE margin이 상한 아래), body 사이 거리다.
constexpr double HullHalf = 10.0;
constexpr double Spacing = 1000.0;
constexpr double DoubleScale = 2.0;
// 메시: x = MeshX 평면의 사각형(앞면 −X), y·z ∈ [0, MeshEdge]다.
constexpr double MeshX = 100.0;
constexpr double MeshEdge = 20.0;
constexpr double RayInside = 5.0;
constexpr double RayLength = 300.0;
constexpr double BehindX = 200.0;
constexpr double DistanceTolerance = 0.05; // cm
constexpr double MassTolerance = 1.0e-3;   // 상대(Jolt float 부피)
// hull byte의 점 배열 길이 칸(uint32 LE) 최상위 byte 자리다(Shape 머리 9·밀도 4·질량 중심 12·관성
// 64·bounds 24 뒤 — ConvexHullShape::SaveBinaryState).
constexpr usize HullPointsLengthHighByte = 9 + 4 + 12 + 64 + 24 + 3;
// Z축 90° 회전의 quaternion 성분(sin 45° = cos 45°)이다.
constexpr double QuarterTurnSine = 0.70710678118654752;
// 다른 margin 설정(쿠킹 기본값과 다름)이다.
constexpr float OtherMarginFraction = 0.25f;

Allocator& DataAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

PhysicsSettings TestSettings() noexcept {
    PhysicsSettings settings;
    settings.maxBodies = TestMaxBodies;
    settings.maxBodyPairs = TestMaxBodyPairs;
    settings.maxContactConstraints = TestMaxContactConstraints;
    settings.tempAllocatorBytes = TestTempAllocatorBytes;
    return settings;
}

SharedPtr<ConvexHullPoints> CubePoints(double half) noexcept {
    auto points = SharedPtr<ConvexHullPoints>::TryMake(DataAllocator(), DataAllocator());
    if (!points) {
        return {};
    }

    bool filled = true;
    for (int corner = 0; corner < 8; ++corner) {
        const Vec3d point((corner & 1) != 0 ? half : -half, (corner & 2) != 0 ? half : -half,
                          (corner & 4) != 0 ? half : -half);
        filled = filled && points.Value()->points.TryPushBack(point).IsOk();
    }

    return filled ? Move(points.Value()) : SharedPtr<ConvexHullPoints>{};
}

SharedPtr<TriangleMeshData> QuadMesh() noexcept {
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(DataAllocator(), DataAllocator());
    if (!mesh) {
        return {};
    }

    TriangleMeshData& data = *mesh.Value();
    const Vec3d corners[] = {Vec3d(MeshX, 0.0, 0.0), Vec3d(MeshX, MeshEdge, 0.0),
                             Vec3d(MeshX, MeshEdge, MeshEdge), Vec3d(MeshX, 0.0, MeshEdge)};
    // 기하 앞면 순서(−X 법선 — 어댑터 경계 4절): (1, 0, 2)·(2, 0, 3).
    const uint32 indices[] = {1u, 0u, 2u, 2u, 0u, 3u};
    bool filled = true;
    for (const Vec3d& corner : corners) {
        filled = filled && data.vertices.TryPushBack(corner).IsOk();
    }

    for (const uint32 index : indices) {
        filled = filled && data.indices.TryPushBack(index).IsOk();
    }

    return filled ? Move(mesh.Value()) : SharedPtr<TriangleMeshData>{};
}

SharedPtr<CookedShape> CookHull(const ConvexHullPoints& points,
                                const PhysicsSettings& settings = TestSettings()) noexcept {
    auto cooked = SharedPtr<CookedShape>::TryMake(DataAllocator(), DataAllocator());
    if (!cooked || !CookConvexShape(points.points.View(), settings, *cooked.Value())) {
        return {};
    }

    return Move(cooked.Value());
}

SharedPtr<CookedShape> CookMesh(const TriangleMeshData& mesh) noexcept {
    auto cooked = SharedPtr<CookedShape>::TryMake(DataAllocator(), DataAllocator());
    if (!cooked || !CookTriangleMeshShape(mesh.vertices.View(), mesh.indices.View(), TestSettings(),
                                          *cooked.Value())) {
        return {};
    }

    return Move(cooked.Value());
}

// 쿠킹 형상 사본이다(byte·형식을 바꿔 쓴다).
SharedPtr<CookedShape> CopyCooked(const CookedShape& source) noexcept {
    auto copy = SharedPtr<CookedShape>::TryMake(DataAllocator(), DataAllocator());
    if (!copy || !copy.Value()->bytes.TryAppend(source.bytes.View())) {
        return {};
    }

    copy.Value()->format = source.format;
    copy.Value()->hash = source.hash;
    return Move(copy.Value());
}

// byte 해시를 다시 맞춘다(해시 뒤의 복원 검사를 시험한다).
void Rehash(CookedShape& cooked) noexcept {
    cooked.hash = ContentHasher::Hash(cooked.bytes.View());
}

bool SameBytes(const CookedShape& left, const CookedShape& right) noexcept {
    return left.bytes.Size() == right.bytes.Size() &&
           platform::MemoryEquals(left.bytes.Data(), right.bytes.Data(), left.bytes.Size());
}

// 쿠킹 형상 Warning을 센다(형식 불일치는 expected 필드 이름이 든 것만 따로 센다).
class CookedWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level != LogLevel::Warning) {
            return Result<void>::Success();
        }

        const StringView message(event.message);
        if (message.Contains("format differs", StringComparison::CaseSensitive)) {
            ++mismatches;
            if (expected != nullptr &&
                message.Contains(StringView(expected), StringComparison::CaseSensitive)) {
                ++named;
            }
        } else if (message.Contains("was rejected", StringComparison::CaseSensitive)) {
            ++rejections;
        }

        return Result<void>::Success();
    }

    const char* expected = nullptr;
    uint32 mismatches = 0;
    uint32 named = 0;
    uint32 rejections = 0;
};

// 시험 범위 Manual 로그다(Pump 뒤 수를 본다).
struct CookedLogs {
    CookedLogs() noexcept : logs(allocator, MakeConfig()) {
        started = logs.Start().IsOk() && logs.AddSink(warnings).IsOk();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    CookedWarnings& Pumped() noexcept {
        (void)logs.Pump();
        return warnings;
    }

    SystemAllocator allocator;
    CookedWarnings warnings;
    LogSystem logs;
    bool started = false;
};

struct CookedScene {
    explicit CookedScene(const PhysicsSettings& physics = TestSettings()) noexcept {
        auto created = physics::JoltPhysicsScene::Create(allocator, physics, nullptr);
        if (created) {
            scene = Move(created.Value());
        }
    }

    Result<PhysicsBodyHandle> TryAdd(Span<const BodyShapeElement> elements, const Vec3d& at,
                                     const Vec3d& scale = Vec3d(1.0, 1.0, 1.0),
                                     BodyMotion motion = BodyMotion::Dynamic) noexcept {
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = elements;
        desc.worldTransform.translation = at;
        desc.worldTransform.scale = scale;
        desc.motion = motion;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        return scene->CreateBody(desc);
    }

    PhysicsBodyHandle Add(Span<const BodyShapeElement> elements, const Vec3d& at,
                          const Vec3d& scale = Vec3d(1.0, 1.0, 1.0),
                          BodyMotion motion = BodyMotion::Dynamic) noexcept {
        auto created = TryAdd(elements, at, scale, motion);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    uint32 SharedCount() const noexcept {
        return scene->Stats().sharedShapes;
    }

    BodyKinematics Kinematics(PhysicsBodyHandle body) noexcept {
        auto read = scene->ReadKinematics(body);
        CHECK(read);
        return read ? read.Value() : BodyKinematics{};
    }

    // start에서 end로 쏜 첫 hit다(complex면 traceComplex).
    bool Trace(const Vec3d& start, const Vec3d& end, bool complex, HitResult& hit) noexcept {
        const QueryFilter filter =
            QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic) |
                                       CollisionObjectTypeBit(CollisionChannel::WorldDynamic));
        QueryParams params;
        params.traceComplex = complex;
        auto traced = scene->TraceLine(start, end, filter, params, TraceMode::First, &hit, nullptr);
        return traced && traced.Value();
    }

    SystemAllocator allocator;
    UniquePtr<physics::JoltPhysicsScene> scene;
    BodySettings settings{allocator};
    uint32 tags = 0;
};

// UE 질량 규칙이다(재질 RaiseMassToPower, 하한 1 g — 7.1.15절).
double UnrealMass(double raw) noexcept {
    return math::Max(deterministic::Pow(raw, DefaultPhysicalMaterialRaiseMassToPower),
                     physics::MinBodyMassKilograms);
}

bool NearRelative(double value, double expected) noexcept {
    return math::Abs(value - expected) <= MassTolerance * math::Abs(expected);
}

// 실행 중 형상을 만드는 구성(RuntimeShapes)에서만 쓴다.
[[maybe_unused]] bool SameVector(const Vec3d& left, const Vec3d& right) noexcept {
    return left.x == right.x && left.y == right.y && left.z == right.z;
}

// 형식의 한 필드를 바꾼다(불일치 시험 — index는 CookedShapeFormatMismatch 비교 순서).
constexpr usize FormatFieldCount = 8;
constexpr const char* FormatFieldNames[FormatFieldCount] = {
    "libraryVersion", "libraryCommit",           "libraryPatch",      "schema", "axisMapping",
    "unitConversion", "collisionMarginFraction", "collisionMarginMax"};

// margin 칸(메시 비교가 보지 않는다)인지다.
bool IsMarginField(usize index) noexcept {
    return index >= FormatFieldCount - 2;
}

void ChangeFormatField(CookedShapeFormat& format, usize index) noexcept {
    switch (index) {
    case 0:
        ++format.libraryVersion;
        break;
    case 1:
        ++format.libraryCommit;
        break;
    case 2:
        ++format.libraryPatch;
        break;
    case 3:
        ++format.schema;
        break;
    case 4:
        ++format.axisMapping;
        break;
    case 5:
        ++format.unitConversion;
        break;
    case 6:
        format.collisionMarginFraction = OtherMarginFraction;
        break;
    default:
        format.collisionMarginMax += 1.0f;
        break;
    }
}

} // namespace

// 쿠킹: 상자 점 hull·사각형 메시가 쿠킹되고 형식은 이 실행 파일의 기본 설정 값이다. 같은 입력을 두
// 번 쿠킹하면 byte·해시가 같다(결정적). 점 부족·범위 밖 index는 실행 중과 같은 InvalidArgument다.
// 불일치 함수는 비교 순서의 첫 필드 이름을 주고, 메시 비교는 margin을 보지 않는다. 쿠킹 뒤 Jolt
// 블록이 남지 않는다.
TEST(Physics_CookedShapeCookAndFormat) {
    CookedLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    const uint64 baseline = physics::JoltLiveAllocations();
    const SharedPtr<ConvexHullPoints> cube = CubePoints(HullHalf);
    const SharedPtr<TriangleMeshData> quad = QuadMesh();
    REQUIRE(cube && quad);
    {
        const SharedPtr<CookedShape> hull = CookHull(*cube);
        const SharedPtr<CookedShape> mesh = CookMesh(*quad);
        const SharedPtr<CookedShape> hullAgain = CookHull(*cube);
        const SharedPtr<CookedShape> meshAgain = CookMesh(*quad);
        REQUIRE(hull && mesh && hullAgain && meshAgain);
        const PhysicsSettings settings = TestSettings();
        const CookedShapeFormat current =
            CurrentCookedShapeFormat(settings.collisionMarginFraction, settings.collisionMarginMax);
        CHECK(CookedShapeFormatMismatch(hull->format, current, true) == nullptr);
        CHECK(CookedShapeFormatMismatch(mesh->format, current, true) == nullptr);
        CHECK(!hull->bytes.IsEmpty() && !mesh->bytes.IsEmpty());
        CHECK(current.libraryCommit == PhysicsLibraryCommit && current.schema == PhysicsCookSchema);
        CHECK(hull->hash == ContentHasher::Hash(hull->bytes.View()));
        CHECK(SameBytes(*hull, *hullAgain) && hull->hash == hullAgain->hash);
        CHECK(SameBytes(*mesh, *meshAgain) && mesh->hash == meshAgain->hash);

        for (usize field = 0; field < FormatFieldCount; ++field) {
            CookedShapeFormat changed = current;
            ChangeFormatField(changed, field);
            const char* name = CookedShapeFormatMismatch(changed, current, true);
            CHECK(name != nullptr && StringView(name) == StringView(FormatFieldNames[field]));
            CHECK((CookedShapeFormatMismatch(changed, current, false) == nullptr) ==
                  IsMarginField(field));
        }

        CookedShape rejected(DataAllocator());
        const Vec3d few[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0)};
        auto tooFew = CookConvexShape(Span<const Vec3d>(few, 3), settings, rejected);
        CHECK(!tooFew && tooFew.Error() == ErrorCode::InvalidArgument);
        const uint32 outside[] = {0u, 1u, 9u};
        auto outOfRange = CookTriangleMeshShape(quad->vertices.View(),
                                                Span<const uint32>(outside, 3), settings, rejected);
        CHECK(!outOfRange && outOfRange.Error() == ErrorCode::InvalidArgument);
        CHECK(logs.Pumped().rejections == 2);
    }

    CHECK(physics::JoltLiveAllocations() == baseline);
}

// 같음: scale 1 쿠킹 hull body는 실행 중 hull body와 질량·관성·ray hit 거리가 bit로 같고(개발
// 구성), 쿠킹 형상만 있는 hull body는 모든 구성에서 만들어지며 같은 크기 상자 body와 질량이
// 같다(Release의 hull). 쿠킹 메시는 앞에서 맞고 단면이면 뒤에서 맞지 않으며 양면이면 뒤에서 맞는다.
TEST(Physics_CookedShapeMatchesRuntime) {
    const uint64 baseline = physics::JoltLiveAllocations();
    {
        CookedScene scene;
        REQUIRE(scene.scene);
        const SharedPtr<ConvexHullPoints> cube = CubePoints(HullHalf);
        REQUIRE(cube);
        const SharedPtr<CookedShape> hull = CookHull(*cube);
        REQUIRE(hull);
        BodyShapeElement withSource = BodyShapeElement::Convex(cube);
        withSource.cooked = hull;
        const BodyShapeElement cookedOnly[] = {BodyShapeElement::CookedConvex(hull)};
        const BodyShapeElement cookedWithSource[] = {withSource};
        const BodyShapeElement box[] = {BodyShapeElement::Box(Vec3d(HullHalf, HullHalf, HullHalf))};
        const PhysicsBodyHandle onlyBody = scene.Add(cookedOnly, Vec3d::Zero());
        const PhysicsBodyHandle sourceBody = scene.Add(cookedWithSource, Vec3d(Spacing, 0.0, 0.0));
        const PhysicsBodyHandle boxBody = scene.Add(box, Vec3d(0.0, Spacing, 0.0));
        REQUIRE(!onlyBody.IsNull() && !sourceBody.IsNull() && !boxBody.IsNull());
        const BodyKinematics only = scene.Kinematics(onlyBody);
        CHECK(NearRelative(only.mass, scene.Kinematics(boxBody).mass));
        CHECK(only.mass == scene.Kinematics(sourceBody).mass);

        HitResult cookedHit;
        REQUIRE(scene.Trace(Vec3d(-RayLength, 0.0, 0.0), Vec3d::Zero(), false, cookedHit));
        const BodyShapeElement runtime[] = {BodyShapeElement::Convex(cube)};
        if constexpr (RuntimeShapes) {
            const PhysicsBodyHandle runtimeBody = scene.Add(runtime, Vec3d(0.0, 0.0, Spacing));
            REQUIRE(!runtimeBody.IsNull());
            const BodyKinematics built = scene.Kinematics(runtimeBody);
            CHECK(only.mass == built.mass);
            CHECK(SameVector(only.inertia, built.inertia));
            HitResult runtimeHit;
            REQUIRE(scene.Trace(Vec3d(-RayLength, 0.0, Spacing), Vec3d(0.0, 0.0, Spacing), false,
                                runtimeHit));
            CHECK(cookedHit.distance == runtimeHit.distance);
        } else {
            // Release: 실행 중 hull은 거부된다(쿠킹 형상만).
            CHECK(!scene.TryAdd(runtime, Vec3d(0.0, 0.0, Spacing)));
        }

        const SharedPtr<TriangleMeshData> quad = QuadMesh();
        REQUIRE(quad);
        const SharedPtr<CookedShape> mesh = CookMesh(*quad);
        REQUIRE(mesh);
        const Vec3d meshAt(0.0, -Spacing, 0.0);
        const Vec3d doubleAt(0.0, -2.0 * Spacing, 0.0);
        const BodyShapeElement single[] = {BodyShapeElement::CookedTriangleMesh(mesh)};
        BodyShapeElement doubled = BodyShapeElement::CookedTriangleMesh(mesh);
        doubled.doubleSided = true;
        const BodyShapeElement twoSided[] = {doubled};
        REQUIRE(!scene.Add(single, meshAt, Vec3d(1.0, 1.0, 1.0), BodyMotion::Static).IsNull());
        REQUIRE(!scene.Add(twoSided, doubleAt, Vec3d(1.0, 1.0, 1.0), BodyMotion::Static).IsNull());
        const Vec3d inside(0.0, RayInside, RayInside);
        HitResult hit;
        REQUIRE(
            scene.Trace(meshAt + inside, meshAt + inside + Vec3d(RayLength, 0.0, 0.0), true, hit));
        CHECK(math::Abs(hit.impactPoint.x - MeshX) <= DistanceTolerance);
        CHECK(hit.impactNormal.x < 0.0);
        const Vec3d behind(BehindX, RayInside, RayInside);
        CHECK(!scene.Trace(meshAt + behind, meshAt + inside, true, hit));
        REQUIRE(scene.Trace(doubleAt + behind, doubleAt + inside, true, hit));
        CHECK(hit.impactNormal.x > 0.0);
        // 장면 공유 항목: 쿠킹 hull 하나(원천 있는 원소도 같은 쿠킹 형상 키), 쿠킹 메시 하나(body
        // 둘), 개발 구성의 실행 중 hull 하나.
        CHECK(scene.SharedCount() == (RuntimeShapes ? 3u : 2u));
    }

    CHECK(physics::JoltLiveAllocations() == baseline);
}

// 불일치: hull·메시 각각 필드마다 원천 있는 원소는 개발 구성에서 실행 중 만들기로 대체되고
// Release에서 거부되며, 쿠킹 형상만 있는 원소는 모든 구성에서 거부된다. 불일치 Warning은 쿠킹
// 형상마다 한 번(필드 이름)이다. 메시는 margin 칸을 보지 않는다. 장면 margin 설정이 쿠킹 값과
// 다르면 hull은 불일치이고 메시는 그대로 복원된다.
TEST(Physics_CookedShapeFormatMismatch) {
    CookedLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    const uint64 baseline = physics::JoltLiveAllocations();
    {
        CookedScene scene;
        REQUIRE(scene.scene);
        const SharedPtr<ConvexHullPoints> cube = CubePoints(HullHalf);
        const SharedPtr<TriangleMeshData> quad = QuadMesh();
        REQUIRE(cube && quad);
        const SharedPtr<CookedShape> hull = CookHull(*cube);
        const SharedPtr<CookedShape> mesh = CookMesh(*quad);
        REQUIRE(hull && mesh);
        for (usize field = 0; field < FormatFieldCount; ++field) {
            for (int meshKind = 0; meshKind < 2; ++meshKind) {
                const bool isMesh = meshKind != 0;
                const SharedPtr<CookedShape> changed = CopyCooked(isMesh ? *mesh : *hull);
                REQUIRE(changed);
                ChangeFormatField(changed->format, field);
                CookedWarnings& counts = logs.Pumped();
                counts.expected = FormatFieldNames[field];
                const uint32 named = counts.named;
                const uint32 mismatches = counts.mismatches;
                const uint32 rejections = counts.rejections;
                BodyShapeElement withSource =
                    isMesh ? BodyShapeElement::TriangleMesh(quad) : BodyShapeElement::Convex(cube);
                withSource.cooked = changed;
                const BodyShapeElement sourced[] = {withSource};
                const BodyShapeElement only[] = {isMesh
                                                     ? BodyShapeElement::CookedTriangleMesh(changed)
                                                     : BodyShapeElement::CookedConvex(changed)};
                const BodyMotion motion = isMesh ? BodyMotion::Static : BodyMotion::Dynamic;
                const Vec3d at(Spacing * static_cast<double>(field + 1),
                               Spacing * static_cast<double>(2 * meshKind), 0.0);
                const Vec3d unit(1.0, 1.0, 1.0);
                auto fallback = scene.TryAdd(sourced, at, unit, motion);
                auto onlyCreated = scene.TryAdd(only, at + Vec3d(0.0, Spacing, 0.0), unit, motion);
                if (isMesh && IsMarginField(field)) {
                    // 메시는 margin 칸을 보지 않는다(radius가 없다): 둘 다 복원.
                    CHECK(fallback && onlyCreated);
                    CHECK(logs.Pumped().mismatches == mismatches);
                    continue;
                }

                CHECK(static_cast<bool>(fallback) == RuntimeShapes);
                CHECK(!onlyCreated && onlyCreated.Error() == ErrorCode::Unsupported);
                // 같은 쿠킹 형상이라 불일치 Warning은 한 번, 거부 Warning은 거부한 body마다.
                CHECK(logs.Pumped().named == named + 1);
                CHECK(logs.Pumped().mismatches == mismatches + 1);
                CHECK(logs.Pumped().rejections == rejections + (RuntimeShapes ? 1u : 2u));
            }
        }

        // 대체 body는 원천 키 항목을 쓴다(같은 cube·quad 원천 — hull 하나·메시 하나), 원천 없는
        // 원소는 항목을 남기지 않는다.
        CHECK(scene.SharedCount() == (RuntimeShapes ? 2u : 0u) + 2u);
    }

    {
        // 장면 margin 설정이 다르다: 기본 설정으로 쿠킹한 hull은 불일치, 메시는 복원.
        PhysicsSettings other = TestSettings();
        other.collisionMarginFraction = OtherMarginFraction;
        CookedScene otherScene(other);
        REQUIRE(otherScene.scene);
        const SharedPtr<ConvexHullPoints> cube = CubePoints(HullHalf);
        const SharedPtr<TriangleMeshData> quad = QuadMesh();
        REQUIRE(cube && quad);
        const SharedPtr<CookedShape> hull = CookHull(*cube);
        const SharedPtr<CookedShape> mesh = CookMesh(*quad);
        REQUIRE(hull && mesh);
        logs.Pumped().expected = "collisionMarginFraction";
        const uint32 named = logs.Pumped().named;
        const BodyShapeElement only[] = {BodyShapeElement::CookedConvex(hull)};
        CHECK(!otherScene.TryAdd(only, Vec3d::Zero()));
        CHECK(logs.Pumped().named == named + 1);
        const BodyShapeElement meshOnly[] = {BodyShapeElement::CookedTriangleMesh(mesh)};
        CHECK(otherScene.TryAdd(meshOnly, Vec3d(0.0, Spacing, 0.0), Vec3d(1.0, 1.0, 1.0),
                                BodyMotion::Static));
        // 같은 margin으로 쿠킹하면 그 장면에서 맞는다.
        const SharedPtr<CookedShape> matching = CookHull(*cube, other);
        REQUIRE(matching);
        const BodyShapeElement matchingOnly[] = {BodyShapeElement::CookedConvex(matching)};
        CHECK(otherScene.TryAdd(matchingOnly, Vec3d(0.0, -Spacing, 0.0)));
    }

    CHECK(physics::JoltLiveAllocations() == baseline);
}

// 손상: 해시가 맞지 않는 byte(길이 칸을 바꾼 byte — 해석하지 않는다), 해시를 다시 맞춘 잘린·남는·빈
// byte, hull 원소의 메시 byte와 메시 원소의 hull byte는 CorruptData 거부와 거부
// Warning이다(대체하지 않는다 — 원천이 있어도). center나 rotation이 있는 쿠킹 원소와 상자 원소의
// 쿠킹 형상은 InvalidArgument 거부다.
TEST(Physics_CookedShapeCorruptRejected) {
    CookedLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    const uint64 baseline = physics::JoltLiveAllocations();
    {
        CookedScene scene;
        REQUIRE(scene.scene);
        const SharedPtr<ConvexHullPoints> cube = CubePoints(HullHalf);
        const SharedPtr<TriangleMeshData> quad = QuadMesh();
        REQUIRE(cube && quad);
        const SharedPtr<CookedShape> hull = CookHull(*cube);
        const SharedPtr<CookedShape> mesh = CookMesh(*quad);
        REQUIRE(hull && mesh);

        // hull: 길이 칸 손상(해시 그대로), 잘림·남음·빔(해시 다시 맞춤), 메시 byte.
        const SharedPtr<CookedShape> lengthChanged = CopyCooked(*hull);
        const SharedPtr<CookedShape> truncated = CopyCooked(*hull);
        const SharedPtr<CookedShape> extended = CopyCooked(*hull);
        const SharedPtr<CookedShape> emptied = CopyCooked(*hull);
        const SharedPtr<CookedShape> meshTruncated = CopyCooked(*mesh);
        REQUIRE(lengthChanged && truncated && extended && emptied && meshTruncated);
        lengthChanged->bytes[HullPointsLengthHighByte] = uint8{0xff};
        REQUIRE(truncated->bytes.TryResize(truncated->bytes.Size() - 1));
        REQUIRE(extended->bytes.TryPushBack(uint8{0}));
        emptied->bytes.Clear();
        REQUIRE(meshTruncated->bytes.TryResize(meshTruncated->bytes.Size() - 1));
        Rehash(*truncated);
        Rehash(*extended);
        Rehash(*emptied);
        Rehash(*meshTruncated);
        const SharedPtr<CookedShape> hullCorrupt[] = {lengthChanged, truncated, extended, emptied,
                                                      mesh};
        const SharedPtr<CookedShape> meshCorrupt[] = {meshTruncated, hull};
        double x = 0.0;
        for (const SharedPtr<CookedShape>& bytes : hullCorrupt) {
            BodyShapeElement withSource = BodyShapeElement::Convex(cube);
            withSource.cooked = bytes;
            const BodyShapeElement sourced[] = {withSource};
            x += Spacing;
            auto created = scene.TryAdd(sourced, Vec3d(x, 0.0, 0.0));
            CHECK(!created && created.Error() == ErrorCode::CorruptData);
        }

        for (const SharedPtr<CookedShape>& bytes : meshCorrupt) {
            BodyShapeElement withSource = BodyShapeElement::TriangleMesh(quad);
            withSource.cooked = bytes;
            const BodyShapeElement sourced[] = {withSource};
            x += Spacing;
            auto created =
                scene.TryAdd(sourced, Vec3d(x, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0), BodyMotion::Static);
            CHECK(!created && created.Error() == ErrorCode::CorruptData);
        }

        CHECK(logs.Pumped().rejections == 7);

        BodyShapeElement placed = BodyShapeElement::CookedConvex(hull);
        placed.center = Vec3d(0.0, 0.0, HullHalf);
        BodyShapeElement turned = BodyShapeElement::CookedConvex(hull);
        turned.rotation = Quatd(0.0, 0.0, QuarterTurnSine, QuarterTurnSine);
        BodyShapeElement boxed = BodyShapeElement::Box(Vec3d(HullHalf, HullHalf, HullHalf));
        boxed.cooked = hull;
        const BodyShapeElement invalid[] = {placed, turned, boxed};
        for (const BodyShapeElement& element : invalid) {
            const BodyShapeElement alone[] = {element};
            auto created = scene.TryAdd(alone, Vec3d::Zero());
            CHECK(!created && created.Error() == ErrorCode::InvalidArgument);
        }

        // 같은 단위 회전(w = −1)은 받는다.
        BodyShapeElement negated = BodyShapeElement::CookedConvex(hull);
        negated.rotation = Quatd(0.0, 0.0, 0.0, -1.0);
        const BodyShapeElement negatedOnly[] = {negated};
        CHECK(scene.TryAdd(negatedOnly, Vec3d(0.0, Spacing, 0.0)));
        CHECK(logs.Pumped().mismatches == 0);
        CHECK(scene.SharedCount() == 1);
    }

    CHECK(physics::JoltLiveAllocations() == baseline);
}

// 공유: 같은 쿠킹 형상 body 둘·scale 2 body는 항목 하나(쿠킹 radius는 byte에 고정), 질량 기여 끔은
// 항목 둘(밀도 — UE 대체 질량), 쿠킹 메시 body 둘은 항목 하나, 같은 쿠킹 형상을 hull 원소로 쓰면
// 다른 키라 캐시를 건너뛰지 않는다(종류 검사 — CorruptData), 모두 없애면 0이다.
TEST(Physics_CookedShapeSharedKeys) {
    CookedLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    const uint64 baseline = physics::JoltLiveAllocations();
    {
        CookedScene scene;
        REQUIRE(scene.scene);
        const SharedPtr<ConvexHullPoints> cube = CubePoints(HullHalf);
        const SharedPtr<TriangleMeshData> quad = QuadMesh();
        REQUIRE(cube && quad);
        const SharedPtr<CookedShape> hull = CookHull(*cube);
        const SharedPtr<CookedShape> mesh = CookMesh(*quad);
        REQUIRE(hull && mesh);
        const BodyShapeElement only[] = {BodyShapeElement::CookedConvex(hull)};
        const PhysicsBodyHandle a = scene.Add(only, Vec3d::Zero());
        const PhysicsBodyHandle b = scene.Add(only, Vec3d(Spacing, 0.0, 0.0));
        const PhysicsBodyHandle scaled = scene.Add(only, Vec3d(2.0 * Spacing, 0.0, 0.0),
                                                   Vec3d(DoubleScale, DoubleScale, DoubleScale));
        REQUIRE(!a.IsNull() && !b.IsNull() && !scaled.IsNull());
        CHECK(scene.SharedCount() == 1);

        BodyShapeElement massless = BodyShapeElement::CookedConvex(hull);
        massless.contributeToMass = false;
        const BodyShapeElement masslessOnly[] = {massless};
        const PhysicsBodyHandle light = scene.Add(masslessOnly, Vec3d(0.0, Spacing, 0.0));
        REQUIRE(!light.IsNull());
        CHECK(scene.SharedCount() == 2);
        CHECK(NearRelative(scene.Kinematics(light).mass,
                           UnrealMass(physics::FallbackBodyMassKilograms)));
        CHECK(scene.Kinematics(a).mass == scene.Kinematics(b).mass);

        const BodyShapeElement meshOnly[] = {BodyShapeElement::CookedTriangleMesh(mesh)};
        const Vec3d unit(1.0, 1.0, 1.0);
        const PhysicsBodyHandle meshA =
            scene.Add(meshOnly, Vec3d(0.0, -Spacing, 0.0), unit, BodyMotion::Static);
        const PhysicsBodyHandle meshB =
            scene.Add(meshOnly, Vec3d(0.0, -2.0 * Spacing, 0.0), unit, BodyMotion::Static);
        REQUIRE(!meshA.IsNull() && !meshB.IsNull());
        CHECK(scene.SharedCount() == 3);
        // 질량 기여 끈 hull 원소가 메시 쿠킹 형상을 쓰면(메시 키와 원천·radius·질량 기여가 같다)
        // 종류 칸으로 다른 키라 복원·종류 검사를 거친다.
        BodyShapeElement crossed = BodyShapeElement::CookedConvex(mesh);
        crossed.contributeToMass = false;
        const BodyShapeElement crossedOnly[] = {crossed};
        auto crossedBody = scene.TryAdd(crossedOnly, Vec3d(0.0, -3.0 * Spacing, 0.0));
        CHECK(!crossedBody && crossedBody.Error() == ErrorCode::CorruptData);
        CHECK(scene.SharedCount() == 3);

        scene.scene->DestroyBody(a);
        scene.scene->DestroyBody(b);
        CHECK(scene.SharedCount() == 3);
        scene.scene->DestroyBody(scaled);
        scene.scene->DestroyBody(light);
        scene.scene->DestroyBody(meshA);
        scene.scene->DestroyBody(meshB);
        CHECK(scene.SharedCount() == 0);
    }

    CHECK(physics::JoltLiveAllocations() == baseline);
}

} // namespace physics_cooked_shape_tests_file
