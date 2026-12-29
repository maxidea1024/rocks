// Physics 모듈 PH7a 물리 재질 시험이다(Docs/Design/PhysicsModule 7.1.31절): 접촉 마찰 결합(두
// 재질 결합 방식의 큰 값, 기본 재질은 장면 설정), 밀도·질량 거듭제곱이 질량에, SetBodyMaterial이
// 질량·마찰을 바꿈, weld 부분 재질, 공유 hull이 밀도별 항목, 컴포넌트 override 재질 해석(PH7a2 —
// World 해석 접점).
#include "../Private/JoltBodyBuild.h"
#include "../Private/JoltPhysicsScene.h"
#include "PhysicsBodyFixture.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/PhysicsShapeCook.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Physics/BodyMaterialResolver.h>
#include <Collision/BodyMaterial.h>
#include <Collision/CollisionShape.h>
#include <World/Physics/BodyWeldDesc.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/TriangleMeshData.h>

namespace physics_material_tests_file {

using namespace rocks;
using physics_test_support::BodyWorldFixture;

namespace {

constexpr uint32 TestMaxBodies = 16;
constexpr uint32 TestMaxBodyPairs = 64;
constexpr uint32 TestMaxContactConstraints = 256;
constexpr uint32 TestTempAllocatorBytes = 4u * 1024u * 1024u;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;

// 바닥(반폭 1000 × 1000 × 10, 윗면 z = 0)과 미끄러지는 상자(반폭 10)다.
constexpr double FloorHalf = 1000.0;
constexpr double FloorThickness = 10.0;
constexpr double BoxHalf = 10.0;
// 처음 수평 속도(cm/s)와 시험 시간(step 수 × step)이다.
constexpr double SlideSpeed = 500.0;
constexpr int SlideSteps = 30;
constexpr float StepSeconds = 1.0f / 60.0f;
// 정착 step 수(상자를 바닥에 놓는다)다.
constexpr int SettleSteps = 10;
// 중력 가속도 크기(cm/s² — 물리 설정 기본)다.
constexpr double Gravity = 980.0;
// 마찰 없는 미끄러짐의 속도 손실 허용치(cm/s)와 마찰 감속의 상대 허용치다.
constexpr double FrictionlessTolerance = 1.0;
constexpr double DecelerationTolerance = 0.2;
constexpr double MassTolerance = 1.0e-3;
// 시험 재질 값이다.
constexpr double DenseDensity = 2.0;
constexpr double ChildDensity = 3.0;
constexpr double LinearPower = 1.0;
constexpr double KilogramsPerGram = 1.0e-3;
constexpr double Spacing = 3000.0;
// 상자 부피 = (2 × 반폭)³의 배수와 weld 자식 자리(반폭 배수), 자식 컴포넌트 표지 번호다.
constexpr double CubeVolumeFactor = 8.0;
constexpr double ChildOffsetHalves = 4.0;
constexpr uint32 ChildTag = 1000;
// 반발 시험: 떨어뜨리는 높이(cm)·최대 step 수, 튀는 속도 비 허용치다.
constexpr double DropHeight = 100.0;
constexpr int MaxDropSteps = 240;
constexpr double BounceTolerance = 0.15;
// 거의 튀지 않음의 상한(속도 비)이다.
constexpr double DeadBounce = 0.1;
// 삼각형 슬롯 시험(PH7b2): 띠 폭(cm), 띠마다 삼각형 수, Jolt 메시 재질 한도를 넘는 띠 수다.
constexpr double StripWidth = 100.0;
constexpr usize TrianglesPerStrip = 2;
constexpr usize StripsBeyondJoltLimit = 33;
// 나뉜 메시 경계 미끄럼 시험: 시작 띠(경계 띠 32보다 둘 앞)와 미는 step 수(경계는 넘고 바닥 끝
// 3300 cm에는 닿지 않는 200 cm)다.
constexpr usize BoundaryStartStrip = StripsBeyondJoltLimit - 3;
constexpr int BoundarySlideSteps = 24;
// hit 재질 시험(PH7b3): 바닥·구의 표면 종류, line trace 높이(cm)다.
constexpr uint8 FloorSurface = 3;
constexpr uint8 BallSurface = 5;
constexpr double TraceHeight = 100.0;

// 원천 에셋이 있는 재질(결합 방식을 재질 값으로 쓴다)의 표지 id다.
constexpr AssetId MaterialAsset{Guid{0x504d415445524941ull, 1}};
constexpr AssetId OtherMaterialAsset{Guid{0x504d415445524941ull, 2}};

// 시험용 해석 접점이다(요청·놓기를 세고, 대기 표지는 시험이 값을 넣을 때 내린다).
struct FakeMaterialResolver final : BodyMaterialResolver {
    Result<void> Request(ObjectHandle component, AssetId material) noexcept override {
        if (failure != ErrorCode::None) {
            ++requests;
            return Result<void>::Failure(failure);
        }

        requested = component;
        asset = material;
        pending = true;
        ++requests;
        return Result<void>::Success();
    }

    void Release(ObjectHandle) noexcept override {
        pending = false;
        ++releases;
    }

    bool IsPending(ObjectHandle) const noexcept override {
        return pending;
    }

    ObjectHandle requested;
    AssetId asset{};
    bool pending = false;
    uint32 requests = 0;
    uint32 releases = 0;
    // None이 아니면 요청을 이 오류로 거부한다.
    ErrorCode failure = ErrorCode::None;
};

// 재질 asset의 soft 참조다(null이면 빈 참조).
SoftObjectRef<Object> MaterialRef(Allocator& allocator, AssetId asset) noexcept {
    SoftObjectRef<Object> value(allocator);
    if (!asset.IsNull()) {
        (void)value.TryAssign(asset, {});
    }

    return value;
}

// override 재질을 쓰지 못한 Warning(PhysMaterialUnresolved) 수를 센다.
class MaterialWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            StringView(event.message)
                .Contains("physical material override", StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

struct MaterialLogs {
    MaterialLogs() noexcept : logs(allocator, MakeConfig()) {
        started = logs.Start().IsOk() && logs.AddSink(warnings).IsOk();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return warnings.count;
    }

    SystemAllocator allocator;
    MaterialWarnings warnings;
    LogSystem logs;
    bool started = false;
};

PhysicsSettings TestSettings() noexcept {
    PhysicsSettings settings;
    settings.maxBodies = TestMaxBodies;
    settings.maxBodyPairs = TestMaxBodyPairs;
    settings.maxContactConstraints = TestMaxContactConstraints;
    settings.tempAllocatorBytes = TestTempAllocatorBytes;
    return settings;
}

struct MaterialScene {
    MaterialScene() noexcept {
        auto created = physics::JoltPhysicsScene::Create(allocator, TestSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
        }

        // 감쇠 없이 마찰만 속도를 줄이게 한다.
        settings.linearDamping = 0.0f;
        settings.angularDamping = 0.0f;
    }

    PhysicsBodyHandle Add(Span<const BodyShapeElement> elements, const Vec3d& at, BodyMotion motion,
                          const BodyMaterial& material, uint32* tag = nullptr,
                          Span<const BodyMaterial> triangleMaterials = {}) noexcept {
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = elements;
        desc.worldTransform.translation = at;
        desc.motion = motion;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        desc.material = material;
        desc.triangleMaterials = triangleMaterials;
        if (tag != nullptr) {
            *tag = tags;
        }

        auto created = scene->CreateBody(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    BodyKinematics Read(PhysicsBodyHandle body) noexcept {
        auto read = scene->ReadKinematics(body);
        CHECK(read);
        return read ? read.Value() : BodyKinematics{};
    }

    bool Steps(int count) noexcept {
        bool stepped = true;
        for (int index = 0; index < count; ++index) {
            stepped = stepped && scene->Step(StepSeconds).IsOk();
        }

        return stepped;
    }

    SystemAllocator allocator;
    UniquePtr<physics::JoltPhysicsScene> scene;
    BodySettings settings{allocator};
    uint32 tags = 0;
};

BodyMaterial WithSource(double friction, CombineMode mode) noexcept {
    BodyMaterial material;
    material.friction = friction;
    material.frictionCombineMode = mode;
    material.source = MaterialAsset;
    return material;
}

// 바닥 위 상자를 SlideSpeed로 밀어 SlideSteps 뒤의 수평 속도를 돌려준다.
double SlideSpeedAfter(const BodyMaterial& floor, const BodyMaterial& box) noexcept {
    MaterialScene scene;
    if (!scene.scene) {
        return -1.0;
    }

    const BodyShapeElement ground[] = {
        BodyShapeElement::Box(Vec3d(FloorHalf, FloorHalf, FloorThickness))};
    const BodyShapeElement cube[] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    (void)scene.Add(ground, Vec3d(0.0, 0.0, -FloorThickness), BodyMotion::Static, floor);
    const PhysicsBodyHandle moving =
        scene.Add(cube, Vec3d(-FloorHalf * 0.5, 0.0, BoxHalf), BodyMotion::Dynamic, box);
    if (moving.IsNull() || !scene.Steps(SettleSteps)) {
        return -1.0;
    }

    scene.scene->SetBodyLinearVelocity(moving, Vec3d(SlideSpeed, 0.0, 0.0), true);
    if (!scene.Steps(SlideSteps)) {
        return -1.0;
    }

    return scene.Read(moving).linearVelocity.x;
}

// 삼각형 슬롯 시험 바닥이다(PH7b2): y축으로 늘어선 띠 strips개(띠 k는 슬롯 k, x는 ±FloorHalf, 폭
// StripWidth, 윗면 z = 0 — 앞면이 위).
SharedPtr<TriangleMeshData> SlotStrips(Allocator& allocator, usize strips) noexcept {
    auto made = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!made) {
        return SharedPtr<TriangleMeshData>();
    }

    TriangleMeshData& mesh = *made.Value();
    for (usize strip = 0; strip < strips; ++strip) {
        const double low = static_cast<double>(strip) * StripWidth;
        const double high = low + StripWidth;
        const auto first = static_cast<uint32>(mesh.vertices.Size());
        const Vec3d corners[] = {Vec3d(-FloorHalf, low, 0.0), Vec3d(FloorHalf, low, 0.0),
                                 Vec3d(FloorHalf, high, 0.0), Vec3d(-FloorHalf, high, 0.0)};
        const uint32 order[] = {0, 1, 2, 0, 2, 3};
        for (const Vec3d& corner : corners) {
            if (!mesh.vertices.TryPushBack(corner)) {
                return SharedPtr<TriangleMeshData>();
            }
        }

        for (const uint32 index : order) {
            if (!mesh.indices.TryPushBack(first + index)) {
                return SharedPtr<TriangleMeshData>();
            }
        }

        for (usize triangle = 0; triangle < TrianglesPerStrip; ++triangle) {
            if (!mesh.materialSlots.TryPushBack(static_cast<uint16>(strip))) {
                return SharedPtr<TriangleMeshData>();
            }
        }
    }

    return Move(made.Value());
}

// 실행 중 메시를 만드는 구성인지다(Release는 쿠킹 형상만 — PhysicsModule 7.1.30절 PH6e3b).
constexpr bool RuntimeMeshes = ROCKS_BUILD_RELEASE == 0;

// 띠 바닥 메시 원소다(SlotStrips). cooked면 슬롯과 함께 구운 쿠킹 형상만 쓴다(원천 없음 — Release
// 경로, PH7b2b). 쿠킹이 실패하면 빈 메시 원소다(body 만들기가 실패해 시험이 드러낸다).
BodyShapeElement StripsElement(Allocator& allocator, usize strips, bool cooked) noexcept {
    SharedPtr<TriangleMeshData> floor = SlotStrips(allocator, strips);
    if (!floor || !cooked) {
        return BodyShapeElement::TriangleMesh(Move(floor));
    }

    auto shape = SharedPtr<CookedShape>::TryMake(allocator, allocator);
    if (!shape ||
        !CookTriangleMeshShape(floor->vertices.View(), floor->indices.View(), TestSettings(),
                               *shape.Value(), floor->materialSlots.View())) {
        return BodyShapeElement::TriangleMesh(SharedPtr<TriangleMeshData>());
    }

    return BodyShapeElement::CookedTriangleMesh(Move(shape.Value()));
}

// 띠 바닥(SlotStrips — 부분 재질 part, 슬롯 재질 표 table) 위 띠 slide에서 상자(기본 재질)를
// SlideSpeed로 민 뒤의 수평 속도다. retable이 있으면 밀기 전에 표를 그것으로 바꾼다. Release는 늘
// 쿠킹 형상이다.
double StripSlideSpeed(usize strips, usize slide, Span<const BodyMaterial> table,
                       const BodyMaterial& part, const Span<const BodyMaterial>* retable = nullptr,
                       bool cooked = false) noexcept {
    MaterialScene scene;
    if (!scene.scene) {
        return -1.0;
    }

    const BodyShapeElement element =
        StripsElement(scene.allocator, strips, cooked || !RuntimeMeshes);
    const BodyShapeElement ground[] = {element};
    uint32 tag = 0;
    const PhysicsBodyHandle mesh =
        scene.Add(ground, Vec3d::Zero(), BodyMotion::Static, part, &tag, table);
    const BodyShapeElement cube[] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    const double y = (static_cast<double>(slide) + 0.5) * StripWidth;
    const PhysicsBodyHandle moving =
        scene.Add(cube, Vec3d(-FloorHalf * 0.5, y, BoxHalf), BodyMotion::Dynamic, BodyMaterial{});
    if (mesh.IsNull() || moving.IsNull()) {
        return -1.0;
    }

    if (retable != nullptr) {
        scene.scene->SetBodyTriangleMaterials(mesh, ObjectHandle{FakeRegistry, tag, FakeGeneration},
                                              *retable);
    }

    if (!scene.Steps(SettleSteps)) {
        return -1.0;
    }

    scene.scene->SetBodyLinearVelocity(moving, Vec3d(SlideSpeed, 0.0, 0.0), true);
    if (!scene.Steps(SlideSteps)) {
        return -1.0;
    }

    return scene.Read(moving).linearVelocity.x;
}

// 슬롯 33개 띠 바닥(모든 슬롯 마찰 0·Min — 실행 중 메시) 위에서 띠 30 가운데의 상자를 +y로 밀어 띠
// 32(나뉜 메시 경계)를 넘긴 뒤의 속도다. split이 거짓이면 모든 삼각형을 슬롯 0으로 둬 메시 하나다
// (기준). 실행 중 메시 구성(RuntimeMeshes)에서만 쓴다.
[[maybe_unused]] Vec3d StripCrossVelocity(bool split) noexcept {
    MaterialScene scene;
    if (!scene.scene) {
        return Vec3d::Zero();
    }

    SharedPtr<TriangleMeshData> floor = SlotStrips(scene.allocator, StripsBeyondJoltLimit);
    if (!floor) {
        return Vec3d::Zero();
    }

    if (!split) {
        for (uint16& slot : floor->materialSlots) {
            slot = 0;
        }
    }

    BodyMaterial table[StripsBeyondJoltLimit];
    for (BodyMaterial& material : table) {
        material = WithSource(0.0, CombineMode::Min);
    }

    const BodyShapeElement ground[] = {BodyShapeElement::TriangleMesh(Move(floor))};
    const BodyShapeElement cube[] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    const double start = (static_cast<double>(BoundaryStartStrip) + 0.5) * StripWidth;
    (void)scene.Add(ground, Vec3d::Zero(), BodyMotion::Static, BodyMaterial{}, nullptr, table);
    const PhysicsBodyHandle moving =
        scene.Add(cube, Vec3d(0.0, start, BoxHalf), BodyMotion::Dynamic, BodyMaterial{});
    if (moving.IsNull() || !scene.Steps(SettleSteps)) {
        return Vec3d::Zero();
    }

    scene.scene->SetBodyLinearVelocity(moving, Vec3d(0.0, SlideSpeed, 0.0), true);
    if (!scene.Steps(BoundarySlideSteps)) {
        return Vec3d::Zero();
    }

    const BodyKinematics state = scene.Read(moving);
    // 경계를 넘었어야 한다(넘지 못했으면 0을 돌려 시험이 드러낸다).
    const double boundary = static_cast<double>(StripsBeyondJoltLimit - 1) * StripWidth;
    return state.location.y > boundary + BoxHalf ? state.linearVelocity : Vec3d::Zero();
}

// 바닥에 떨어뜨린 구의 튀는 속도 비(튄 직후 위 속도 / 닿기 직전 아래 속도)다.
double BounceRatio(const BodyMaterial& floor, const BodyMaterial& ball) noexcept {
    MaterialScene scene;
    if (!scene.scene) {
        return -1.0;
    }

    const BodyShapeElement ground[] = {
        BodyShapeElement::Box(Vec3d(FloorHalf, FloorHalf, FloorThickness))};
    const BodyShapeElement sphere[] = {BodyShapeElement::Sphere(BoxHalf)};
    (void)scene.Add(ground, Vec3d(0.0, 0.0, -FloorThickness), BodyMotion::Static, floor);
    const PhysicsBodyHandle dropped =
        scene.Add(sphere, Vec3d(0.0, 0.0, DropHeight), BodyMotion::Dynamic, ball);
    double falling = 0.0;
    for (int step = 0; step < MaxDropSteps; ++step) {
        if (!scene.Steps(1)) {
            return -1.0;
        }

        // 닿기 직전 속도는 가장 빠른 낙하 속도다(튀지 않는 구는 닿은 뒤 1e-7 cm/s 수준의 아래
        // 속도가 남아 마지막 값으로 덮으면 비가 커진다 — double 위치 build에서 실제로 났다).
        const double vertical = scene.Read(dropped).linearVelocity.z;
        if (vertical < 0.0) {
            falling = math::Max(falling, -vertical);
        } else if (falling > 0.0) {
            return vertical / falling;
        }
    }

    return 0.0;
}

// 바닥 위에 루트 상자와 그 옆에 weld한 자식 상자를 놓고 SlideSpeed로 민 뒤의 수평 속도다(루트는
// 기본 재질, 자식은 child 재질).
double WeldedSlideSpeedAfter(const BodyMaterial& child) noexcept {
    MaterialScene scene;
    if (!scene.scene) {
        return -1.0;
    }

    const BodyShapeElement ground[] = {
        BodyShapeElement::Box(Vec3d(FloorHalf, FloorHalf, FloorThickness))};
    const BodyShapeElement cube[] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    (void)scene.Add(ground, Vec3d(0.0, 0.0, -FloorThickness), BodyMotion::Static, BodyMaterial{});
    const PhysicsBodyHandle root =
        scene.Add(cube, Vec3d(-FloorHalf * 0.5, 0.0, BoxHalf), BodyMotion::Dynamic, BodyMaterial{});
    BodyWeldDesc weld;
    weld.component = ObjectHandle{FakeRegistry, ChildTag, FakeGeneration};
    weld.actor = weld.component;
    weld.geometry = cube;
    weld.relative.translation = Vec3d(0.0, ChildOffsetHalves * BoxHalf, 0.0);
    weld.material = child;
    if (root.IsNull() || !scene.scene->WeldBody(root, weld) || !scene.Steps(SettleSteps)) {
        return -1.0;
    }

    scene.scene->SetBodyLinearVelocity(root, Vec3d(SlideSpeed, 0.0, 0.0), true);
    if (!scene.Steps(SlideSteps)) {
        return -1.0;
    }

    return scene.Read(root).linearVelocity.x;
}

} // namespace

// 반발 결합: 반발 1·Max 재질 바닥과 기본 재질 구는 Max(1, 0.3) = 1로 거의 같은 속도로 튀고, 반발
// 0·Min 재질 바닥은 Min(0, 0.3) = 0으로 튀지 않는다. Multiply(0.5 × 0.3)는 그 사이다.
TEST(PhysicsMaterial_ContactRestitutionCombine) {
    const BodyMaterial fallback;
    BodyMaterial bouncy;
    bouncy.restitution = 1.0;
    bouncy.restitutionCombineMode = CombineMode::Max;
    bouncy.source = MaterialAsset;
    CHECK(math::Abs(BounceRatio(bouncy, fallback) - 1.0) <= BounceTolerance);
    BodyMaterial dead = bouncy;
    dead.restitution = 0.0;
    dead.restitutionCombineMode = CombineMode::Min;
    CHECK(BounceRatio(dead, fallback) <= DeadBounce);
    BodyMaterial scaled = bouncy;
    scaled.restitution = 0.5;
    scaled.restitutionCombineMode = CombineMode::Multiply;
    const double expected = 0.5 * DefaultPhysicalMaterialRestitution;
    CHECK(math::Abs(BounceRatio(scaled, fallback) - expected) <= BounceTolerance);
}

// weld 부분 재질 접촉: 마찰 0·Min 자식은 미끄럽고 루트는 기본 마찰이라, 속도가 둘 다 마찰인 경우와
// 마찰 없는 경우 사이다(부분마다 결합 — 합친 manifold가 한 부분 재질로 결합하지 않는다).
TEST(PhysicsMaterial_WeldPartContactFriction) {
    const double gripped = WeldedSlideSpeedAfter(BodyMaterial{});
    const double mixed = WeldedSlideSpeedAfter(WithSource(0.0, CombineMode::Min));
    CHECK(gripped >= 0.0 && mixed > gripped + FrictionlessTolerance);
    CHECK(mixed < SlideSpeed - FrictionlessTolerance);
}

// 장면 접점 검증: 범위 밖 재질(음수 마찰·반발 1 초과·비유한 밀도·거듭제곱 0)은 body를 만들지 않고,
// SetBodyMaterial은 옛 재질을 둔다. 접촉 값만 바꾸면 질량은 그대로다.
TEST(PhysicsMaterial_InvalidValuesRejected) {
    MaterialScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement cube[] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    BodyMaterial bad[4];
    bad[0].friction = -1.0;
    bad[1].restitution = 2.0;
    bad[2].density = platform::PlatformMath::Infinity<double>();
    bad[3].raiseMassToPower = 0.0;
    for (const BodyMaterial& material : bad) {
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++scene.tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = cube;
        desc.motion = BodyMotion::Dynamic;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &scene.settings;
        desc.material = material;
        auto created = scene.scene->CreateBody(desc);
        CHECK(!created && created.Error() == ErrorCode::InvalidArgument);
    }

    uint32 tag = 0;
    const PhysicsBodyHandle body =
        scene.Add(cube, Vec3d::Zero(), BodyMotion::Dynamic, BodyMaterial{}, &tag);
    REQUIRE(!body.IsNull());
    const ObjectHandle component{FakeRegistry, tag, FakeGeneration};
    const double mass = scene.Read(body).mass;
    scene.scene->SetBodyMaterial(body, component, bad[0]);
    BodyMaterial slippery = WithSource(0.0, CombineMode::Min);
    scene.scene->SetBodyMaterial(body, component, slippery);
    CHECK(scene.Read(body).mass == mass);
}

// 컴포넌트 override 재질(PH7a2): 등록 때 접점에 요청하고 값을 처음 기다리는 동안은 body를 만들지
// 않으며 시작 준비가 아니다. 옛 요청·범위 밖 값·원천이 다른 값은 거부하고, 값(밀도 2·거듭제곱 1)이
// 들어오면 그 재질로 body를 만든다. 실패 통지(null)는 기본 재질로 되돌린다. override를 바꾸면 놓고
// 다시 요청하며 새 값이 올 때까지 지금 값을 둔다. null이면 놓고 기본 재질로 바꾼다. 등록 해제가
// 요청을 놓는다.
TEST(PhysicsMaterial_ComponentOverrideResolution) {
    // 접점은 World 정리(컴포넌트 해제가 놓는다)보다 오래 산다.
    FakeMaterialResolver resolver;
    BodyWorldFixture fixture;
    REQUIRE(fixture.registered && fixture.world && fixture.world->Initialize());
    REQUIRE(fixture.world->SetBodyMaterialResolver(&resolver));
    REQUIRE(fixture.world->BeginPlay());
    BodyMaterial dense;
    dense.density = DenseDensity;
    dense.raiseMassToPower = LinearPower;
    dense.source = MaterialAsset;
    const ObjectHandle box = fixture.SpawnShape<BoxComponent>([&](BoxComponent& shape) noexcept {
        (void)shape.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
        shape.SetSimulatePhysics(true);
        CHECK(shape.SetPhysMaterialOverride(MaterialRef(fixture.allocator, MaterialAsset)));
    });
    REQUIRE(!box.IsNull());
    CHECK(resolver.requests == 1u && resolver.requested == box && resolver.asset == MaterialAsset);
    const double volume = CubeVolumeFactor * BoxHalf * BoxHalf * BoxHalf;
    const double denseMass = volume * DenseDensity * KilogramsPerGram;
    const double defaultMass =
        deterministic::Pow(volume * DefaultPhysicalMaterialDensity * KilogramsPerGram,
                           DefaultPhysicalMaterialRaiseMassToPower);
    const auto withBox = [&](auto&& body) noexcept {
        return fixture.world->With<PrimitiveComponent>(box,
                                                       [&](PrimitiveComponent& shape) noexcept {
                                                           body(shape);
                                                           return Result<void>::Success();
                                                       });
    };
    REQUIRE(withBox([&](PrimitiveComponent& shape) noexcept {
        CHECK(shape.IsBodyMaterialPending() && !shape.IsReadyToStart());
        CHECK(shape.BodyHandle().IsNull());
        CHECK(shape.ApplyOverrideBodyMaterial(OtherMaterialAsset, &dense).Error() ==
              ErrorCode::InvalidArgument);
        BodyMaterial negative = dense;
        negative.density = -1.0;
        CHECK(shape.ApplyOverrideBodyMaterial(MaterialAsset, &negative).Error() ==
              ErrorCode::InvalidArgument);
        BodyMaterial foreign = dense;
        foreign.source = OtherMaterialAsset;
        CHECK(shape.ApplyOverrideBodyMaterial(MaterialAsset, &foreign).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(shape.BodyHandle().IsNull());
        resolver.pending = false;
        CHECK(shape.ApplyOverrideBodyMaterial(MaterialAsset, &dense));
        CHECK(shape.HasOverrideBodyMaterial() && shape.GetBodyMaterial() == dense);
        CHECK(!shape.IsBodyMaterialPending() && !shape.BodyHandle().IsNull());
    }));
    CHECK(math::Abs(fixture.Kinematics(box).mass - denseMass) <= MassTolerance * denseMass);

    REQUIRE(withBox([&](PrimitiveComponent& shape) noexcept {
        CHECK(shape.ApplyOverrideBodyMaterial(MaterialAsset, nullptr));
        CHECK(!shape.HasOverrideBodyMaterial() && shape.GetBodyMaterial() == BodyMaterial{});
    }));
    CHECK(math::Abs(fixture.Kinematics(box).mass - defaultMass) <= MassTolerance * defaultMass);

    REQUIRE(withBox([&](PrimitiveComponent& shape) noexcept {
        CHECK(shape.ApplyOverrideBodyMaterial(MaterialAsset, &dense));
        CHECK(shape.SetPhysMaterialOverride(MaterialRef(fixture.allocator, OtherMaterialAsset)));
        // 바꾸면 옛 요청을 놓고 새 재질을 요청한다. 새 값이 올 때까지 지금 값을 둔다.
        CHECK(shape.HasOverrideBodyMaterial() && shape.GetBodyMaterial() == dense);
        CHECK(resolver.releases == 1u && resolver.requests == 2u &&
              resolver.asset == OtherMaterialAsset);
        // 옛 재질의 늦은 값은 거부한다.
        CHECK(shape.ApplyOverrideBodyMaterial(MaterialAsset, &dense).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(shape.SetPhysMaterialOverride(MaterialRef(fixture.allocator, AssetId{})));
        CHECK(!shape.HasOverrideBodyMaterial() && shape.GetBodyMaterial() == BodyMaterial{});
        CHECK(resolver.releases == 2u && resolver.requests == 2u);
        CHECK(shape.SetPhysMaterialOverride(MaterialRef(fixture.allocator, MaterialAsset)));
        CHECK(resolver.requests == 3u);
    }));
    CHECK(math::Abs(fixture.Kinematics(box).mass - defaultMass) <= MassTolerance * defaultMass);
    REQUIRE(fixture.world->Shutdown());
    CHECK(resolver.releases == 4u);
}

// 접점 없는 World·요청 실패: override가 있어도 컴포넌트는 기본 재질로 body를 만들고 대기하지 않으며
// Warning PhysMaterialUnresolved를 남긴다(조용히 넘기지 않는다). 하위 객체 경로도 같다.
TEST(PhysicsMaterial_UnresolvedOverrideUsesDefaultWithWarning) {
    MaterialLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    const double volume = CubeVolumeFactor * BoxHalf * BoxHalf * BoxHalf;
    const double defaultMass =
        deterministic::Pow(volume * DefaultPhysicalMaterialDensity * KilogramsPerGram,
                           DefaultPhysicalMaterialRaiseMassToPower);
    const auto spawnUnresolved = [&](BodyWorldFixture& fixture, StringView path) noexcept {
        const ObjectHandle box =
            fixture.SpawnShape<BoxComponent>([&](BoxComponent& shape) noexcept {
                (void)shape.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
                shape.SetSimulatePhysics(true);
                SoftObjectRef<Object> material(fixture.allocator);
                CHECK(material.TryAssign(MaterialAsset, path));
                CHECK(shape.SetPhysMaterialOverride(material));
            });
        REQUIRE(!box.IsNull());
        CHECK(math::Abs(fixture.Kinematics(box).mass - defaultMass) <= MassTolerance * defaultMass);
        CHECK(fixture.world
                  ->With<PrimitiveComponent>(
                      box,
                      [](PrimitiveComponent& shape) noexcept {
                          CHECK(!shape.IsBodyMaterialPending() && shape.IsReadyToStart());
                          CHECK(shape.GetPhysMaterialOverride().asset == MaterialAsset);
                          return Result<void>::Success();
                      })
                  .IsOk());
    };

    {
        BodyWorldFixture fixture;
        REQUIRE(fixture.registered && fixture.world && fixture.world->Initialize() &&
                fixture.world->BeginPlay());
        spawnUnresolved(fixture, {});
        CHECK(logs.Warnings() == 1u);
    }

    FakeMaterialResolver resolver;
    resolver.failure = ErrorCode::NotFound;
    BodyWorldFixture fixture;
    REQUIRE(fixture.registered && fixture.world && fixture.world->Initialize());
    REQUIRE(fixture.world->SetBodyMaterialResolver(&resolver));
    REQUIRE(fixture.world->BeginPlay());
    spawnUnresolved(fixture, {});
    CHECK(logs.Warnings() == 2u && resolver.requests == 1u);
    spawnUnresolved(fixture, "Part");
    CHECK(logs.Warnings() == 3u && resolver.requests == 1u);
    REQUIRE(fixture.world->Shutdown());
}

// 삼각형 슬롯 재질(PH7b2 — UE face 재질): 슬롯 0 띠(마찰 0·Min)에서는 미끄러지고 슬롯 1 띠(기본)
// 에서는 감속한다. 표가 비면 모든 삼각형이 부분 재질이다(부분이 미끄러우면 둘 다 미끄럽다).
// SetBodyTriangleMaterials로 바꾸면 다음 접촉부터 새 표다.
TEST(PhysicsMaterial_TriangleSlotFriction) {
    const BodyMaterial slippery = WithSource(0.0, CombineMode::Min);
    const BodyMaterial table[] = {slippery, BodyMaterial{}};
    const double onSlippery = StripSlideSpeed(2, 0, table, BodyMaterial{});
    const double onGrippy = StripSlideSpeed(2, 1, table, BodyMaterial{});
    CHECK(math::Abs(onSlippery - SlideSpeed) <= FrictionlessTolerance);
    CHECK(onGrippy >= 0.0 && onGrippy < SlideSpeed - FrictionlessTolerance);

    // 표 없음: 부분 재질(미끄러움)이 모든 삼각형이다(UE body override).
    const double untabled = StripSlideSpeed(2, 1, {}, slippery);
    CHECK(math::Abs(untabled - SlideSpeed) <= FrictionlessTolerance);

    // 표 바꾸기: 슬롯 1을 미끄럽게.
    const BodyMaterial swapped[] = {BodyMaterial{}, slippery};
    const Span<const BodyMaterial> retable(swapped);
    const double retabled = StripSlideSpeed(2, 1, table, BodyMaterial{}, &retable);
    CHECK(math::Abs(retabled - SlideSpeed) <= FrictionlessTolerance);

    // 범위 밖 표로 바꾸기는 Warning 뒤 옛 표를 둔다(슬롯 0은 여전히 미끄럽다).
    BodyMaterial bad[2];
    bad[0].friction = -1.0;
    const Span<const BodyMaterial> rejected(bad);
    const double kept = StripSlideSpeed(2, 0, table, BodyMaterial{}, &rejected);
    CHECK(math::Abs(kept - SlideSpeed) <= FrictionlessTolerance);
}

// weld 부분의 삼각형 표: 범위 밖 표를 가진 자식은 weld하지 않는다(InvalidArgument — 루트 body는
// 그대로다).
TEST(PhysicsMaterial_WeldTriangleTableValidation) {
    MaterialScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement cube[] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    const PhysicsBodyHandle root =
        scene.Add(cube, Vec3d::Zero(), BodyMotion::Dynamic, BodyMaterial{});
    REQUIRE(!root.IsNull());
    const BodyShapeElement mesh[] = {StripsElement(scene.allocator, 1, !RuntimeMeshes)};
    BodyMaterial bad[1];
    bad[0].restitution = 2.0;
    BodyWeldDesc weld;
    weld.component = ObjectHandle{FakeRegistry, ChildTag, FakeGeneration};
    weld.actor = weld.component;
    weld.geometry = mesh;
    weld.relative.translation = Vec3d(0.0, ChildOffsetHalves * BoxHalf, 0.0);
    weld.triangleMaterials = bad;
    CHECK(scene.scene->WeldBody(root, weld).Error() == ErrorCode::InvalidArgument);
    const BodyMaterial good[1];
    weld.triangleMaterials = good;
    CHECK(scene.scene->WeldBody(root, weld));
}

// 나뉜 메시 경계 미끄럼(PH7b2a 한계 확인): 슬롯 33개로 나뉜 메시의 경계를 넘는 마찰 없는 상자는
// 나누지 않은 메시와 같은 속도로 지나간다(경계 모서리에 걸려 서거나 튀지 않는다). 실행 중 메시
// 구성만이다.
TEST(PhysicsMaterial_SplitMeshBoundarySlide) {
    if constexpr (RuntimeMeshes) {
        const Vec3d split = StripCrossVelocity(true);
        const Vec3d single = StripCrossVelocity(false);
        CHECK(single.y > SlideSpeed - FrictionlessTolerance);
        CHECK(math::Abs(split.y - single.y) <= FrictionlessTolerance);
        CHECK(math::Abs(split.z) <= FrictionlessTolerance);
    }
}

// 쿠킹 삼각형 슬롯(PH7b2b): 슬롯과 함께 구운 띠 바닥(쿠킹 형상만)도 슬롯 재질을 쓴다. 쿠킹 표는
// 압축 번호 → 슬롯이다. 33슬롯은 슬롯 없이 굽는다(Warning). 32개 넘는 표는 손상(CorruptData)이다.
TEST(PhysicsMaterial_CookedTriangleSlots) {
    const BodyMaterial slippery = WithSource(0.0, CombineMode::Min);
    const BodyMaterial table[] = {slippery, BodyMaterial{}};
    const double onSlippery = StripSlideSpeed(2, 0, table, BodyMaterial{}, nullptr, true);
    const double onGrippy = StripSlideSpeed(2, 1, table, BodyMaterial{}, nullptr, true);
    CHECK(math::Abs(onSlippery - SlideSpeed) <= FrictionlessTolerance);
    CHECK(onGrippy >= 0.0 && onGrippy < SlideSpeed - FrictionlessTolerance);

    SystemAllocator allocator;
    SharedPtr<TriangleMeshData> two = SlotStrips(allocator, 2);
    REQUIRE(two);
    CookedShape cooked(allocator);
    REQUIRE(CookTriangleMeshShape(two->vertices.View(), two->indices.View(), TestSettings(), cooked,
                                  two->materialSlots.View()));
    REQUIRE(cooked.materialSlots.Size() == 2);
    CHECK(cooked.materialSlots[0] == 0 && cooked.materialSlots[1] == 1);

    SharedPtr<TriangleMeshData> many = SlotStrips(allocator, StripsBeyondJoltLimit);
    REQUIRE(many);
    CookedShape plain(allocator);
    REQUIRE(CookTriangleMeshShape(many->vertices.View(), many->indices.View(), TestSettings(),
                                  plain, many->materialSlots.View()));
    CHECK(plain.materialSlots.IsEmpty());

    for (usize index = 0; index < StripsBeyondJoltLimit; ++index) {
        REQUIRE(cooked.materialSlots.TryPushBack(static_cast<uint16>(index)));
    }

    CHECK(physics::RestoreCookedShape(cooked, JPH::EShapeSubType::Mesh).Error() ==
          ErrorCode::CorruptData);

    // 메시가 아닌 쿠킹 형상(hull)에 슬롯 표가 있으면 손상이다.
    const Vec3d corners[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(BoxHalf, 0.0, 0.0),
                             Vec3d(0.0, BoxHalf, 0.0), Vec3d(0.0, 0.0, BoxHalf)};
    CookedShape hull(allocator);
    REQUIRE(CookConvexShape(corners, TestSettings(), hull));
    REQUIRE(hull.materialSlots.TryPushBack(0));
    CHECK(physics::RestoreCookedShape(hull, JPH::EShapeSubType::ConvexHull).Error() ==
          ErrorCode::CorruptData);
}

// Jolt 메시 재질 한도(32) 너머: 슬롯 33개 메시는 나뉘어 만들어지고 마지막 슬롯(32) 띠도 자기 재질을
// 쓴다. 범위 밖 재질 표는 body를 만들지 않는다.
TEST(PhysicsMaterial_TriangleSlotsBeyondJoltLimit) {
    MaterialScene probe;
    REQUIRE(probe.scene);
    BodyMaterial table[StripsBeyondJoltLimit];
    table[StripsBeyondJoltLimit - 1] = WithSource(0.0, CombineMode::Min);
    // 쿠킹 형상은 32개 넘는 슬롯을 싣지 않으므로(슬롯 없이 굽는다) 실행 중 메시 구성에서만 본다.
    if constexpr (RuntimeMeshes) {
        const double last = StripSlideSpeed(StripsBeyondJoltLimit, StripsBeyondJoltLimit - 1, table,
                                            BodyMaterial{});
        const double before = StripSlideSpeed(StripsBeyondJoltLimit, StripsBeyondJoltLimit - 2,
                                              table, BodyMaterial{});
        CHECK(math::Abs(last - SlideSpeed) <= FrictionlessTolerance);
        CHECK(before >= 0.0 && before < SlideSpeed - FrictionlessTolerance);
    }

    SharedPtr<TriangleMeshData> floor = SlotStrips(probe.allocator, 2);
    REQUIRE(floor);
    const BodyShapeElement ground[] = {BodyShapeElement::TriangleMesh(Move(floor))};
    BodyMaterial bad[2];
    bad[1].restitution = 2.0;
    BodyCreateDesc desc;
    desc.component = ObjectHandle{FakeRegistry, ++probe.tags, FakeGeneration};
    desc.actor = desc.component;
    desc.geometry = ground;
    desc.motion = BodyMotion::Static;
    desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
    desc.settings = &probe.settings;
    desc.triangleMaterials = bad;
    auto created = probe.scene->CreateBody(desc);
    CHECK(!created && created.Error() == ErrorCode::InvalidArgument);
}

// hit 재질(PH7b3 — UE FHitResult::PhysMaterial): returnPhysicalMaterial이면 질의 hit가 맞은 부분
// 재질을 싣고(끄면 null·0), 삼각형이면 그 슬롯 재질이다. 접촉 hit의 hit 재질은 상대 쪽, self는 내
// 쪽이다(UE NotifyHit).
TEST(PhysicsMaterial_HitMaterials) {
    MaterialScene scene;
    REQUIRE(scene.scene);
    scene.settings.notifyRigidBodyCollision = true;
    BodyMaterial floorMaterial = WithSource(DefaultPhysicalMaterialFriction, CombineMode::Average);
    floorMaterial.surfaceType = FloorSurface;
    BodyMaterial ballMaterial;
    ballMaterial.source = OtherMaterialAsset;
    ballMaterial.surfaceType = BallSurface;
    const BodyShapeElement ground[] = {
        BodyShapeElement::Box(Vec3d(FloorHalf, FloorHalf, FloorThickness))};
    const BodyShapeElement sphere[] = {BodyShapeElement::Sphere(BoxHalf)};
    uint32 ballTag = 0;
    uint32 floorTag = 0;
    REQUIRE(!scene
                 .Add(ground, Vec3d(0.0, 0.0, -FloorThickness), BodyMotion::Static, floorMaterial,
                      &floorTag)
                 .IsNull());
    REQUIRE(
        !scene.Add(sphere, Vec3d(0.0, 0.0, DropHeight), BodyMotion::Dynamic, ballMaterial, &ballTag)
             .IsNull());

    const QueryFilter filter =
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));
    const Vec3d side(FloorHalf * 0.5, 0.0, TraceHeight);
    QueryParams plain;
    HitResult hit;
    REQUIRE(scene.scene->TraceLine(side, side - Vec3d(0.0, 0.0, 2.0 * TraceHeight), filter, plain,
                                   TraceMode::First, &hit, nullptr));
    CHECK(hit.blockingHit && hit.physicalMaterial.IsNull() && hit.surfaceType == 0);
    QueryParams withMaterial;
    withMaterial.returnPhysicalMaterial = true;
    REQUIRE(scene.scene->TraceLine(side, side - Vec3d(0.0, 0.0, 2.0 * TraceHeight), filter,
                                   withMaterial, TraceMode::First, &hit, nullptr));
    CHECK(hit.physicalMaterial == MaterialAsset && hit.surfaceType == FloorSurface);

    // 모든 hit 모드와 shape sweep도 같다.
    Array<HitResult> all(scene.allocator);
    REQUIRE(scene.scene->TraceLine(side, side - Vec3d(0.0, 0.0, 2.0 * TraceHeight), filter,
                                   withMaterial, TraceMode::All, nullptr, &all));
    REQUIRE(!all.IsEmpty());
    CHECK(all[0].physicalMaterial == MaterialAsset && all[0].surfaceType == FloorSurface);
    HitResult swept;
    REQUIRE(scene.scene->TraceShape(side, side - Vec3d(0.0, 0.0, 2.0 * TraceHeight),
                                    Quatd::Identity(), CollisionShape::Sphere(BoxHalf), filter,
                                    withMaterial, TraceMode::First, &swept, nullptr));
    CHECK(swept.physicalMaterial == MaterialAsset && swept.surfaceType == FloorSurface);

    const ObjectHandle ball{FakeRegistry, ballTag, FakeGeneration};
    const ObjectHandle floorComponent{FakeRegistry, floorTag, FakeGeneration};
    bool floorFound = false;
    bool found = false;
    for (int step = 0; step < MaxDropSteps && !found; ++step) {
        REQUIRE(scene.Steps(1));
        for (const PhysicsContactHit& contact : scene.scene->TakeContactHits()) {
            if (contact.myComponent == ball) {
                found = true;
                CHECK(contact.hit.physicalMaterial == MaterialAsset &&
                      contact.hit.surfaceType == FloorSurface);
                CHECK(contact.selfPhysicalMaterial == OtherMaterialAsset &&
                      contact.selfSurfaceType == BallSurface);
            } else if (contact.myComponent == floorComponent) {
                // 바닥 쪽은 거꾸로다(상대 = 구).
                floorFound = true;
                CHECK(contact.hit.physicalMaterial == OtherMaterialAsset &&
                      contact.selfPhysicalMaterial == MaterialAsset);
            }
        }
    }

    CHECK(found && floorFound);
}

// hit 재질 계수(PH7b3 — Plume PUR18, UE PhysMaterial->Friction·Restitution):
// returnPhysicalMaterial이면 질의 hit가 맞은 재질의 마찰·반발을 싣고(끄면 0), 기본 재질이면
// 0.7·0.3이다. 접촉 hit는 상대 재질 값이다.
TEST(PhysicsMaterial_HitMaterialCoefficients) {
    constexpr double FloorFriction = 0.4;
    constexpr double FloorRestitution = 0.6;
    MaterialScene scene;
    REQUIRE(scene.scene);
    scene.settings.notifyRigidBodyCollision = true;
    BodyMaterial floorMaterial = WithSource(FloorFriction, CombineMode::Average);
    floorMaterial.restitution = FloorRestitution;
    floorMaterial.surfaceType = FloorSurface;
    const BodyShapeElement ground[] = {
        BodyShapeElement::Box(Vec3d(FloorHalf, FloorHalf, FloorThickness))};
    const BodyShapeElement sphere[] = {BodyShapeElement::Sphere(BoxHalf)};
    const BodyShapeElement pillar[] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    uint32 ballTag = 0;
    uint32 floorTag = 0;
    REQUIRE(!scene
                 .Add(ground, Vec3d(0.0, 0.0, -FloorThickness), BodyMotion::Static, floorMaterial,
                      &floorTag)
                 .IsNull());
    REQUIRE(!scene
                 .Add(sphere, Vec3d(0.0, 0.0, DropHeight), BodyMotion::Dynamic, BodyMaterial{},
                      &ballTag)
                 .IsNull());
    // 기본 재질 기둥(바닥 위, 구와 떨어진 자리)이다.
    const Vec3d pillarAt(-FloorHalf * 0.5, 0.0, BoxHalf);
    REQUIRE(!scene.Add(pillar, pillarAt, BodyMotion::Static, BodyMaterial{}, nullptr).IsNull());

    const QueryFilter filter =
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));
    const Vec3d down(0.0, 0.0, 2.0 * TraceHeight);
    const Vec3d side(FloorHalf * 0.5, 0.0, TraceHeight);
    QueryParams plain;
    HitResult hit;
    REQUIRE(
        scene.scene->TraceLine(side, side - down, filter, plain, TraceMode::First, &hit, nullptr));
    CHECK(hit.blockingHit && hit.friction == 0.0 && hit.restitution == 0.0);
    QueryParams withMaterial;
    withMaterial.returnPhysicalMaterial = true;
    REQUIRE(scene.scene->TraceLine(side, side - down, filter, withMaterial, TraceMode::First, &hit,
                                   nullptr));
    CHECK(hit.friction == FloorFriction && hit.restitution == FloorRestitution);
    const Vec3d overPillar = pillarAt + Vec3d(0.0, 0.0, TraceHeight);
    REQUIRE(scene.scene->TraceLine(overPillar, overPillar - down, filter, withMaterial,
                                   TraceMode::First, &hit, nullptr));
    CHECK(hit.physicalMaterial.IsNull());
    CHECK(hit.friction == DefaultPhysicalMaterialFriction &&
          hit.restitution == DefaultPhysicalMaterialRestitution);

    const ObjectHandle ball{FakeRegistry, ballTag, FakeGeneration};
    const ObjectHandle floorComponent{FakeRegistry, floorTag, FakeGeneration};
    bool ballFound = false;
    bool floorFound = false;
    for (int step = 0; step < MaxDropSteps && !(ballFound && floorFound); ++step) {
        REQUIRE(scene.Steps(1));
        for (const PhysicsContactHit& contact : scene.scene->TakeContactHits()) {
            if (contact.myComponent == ball) {
                ballFound = true;
                CHECK(contact.hit.friction == FloorFriction &&
                      contact.hit.restitution == FloorRestitution);
            } else if (contact.myComponent == floorComponent && contact.otherComponent == ball) {
                floorFound = true;
                CHECK(contact.hit.friction == DefaultPhysicalMaterialFriction &&
                      contact.hit.restitution == DefaultPhysicalMaterialRestitution);
            }
        }
    }

    CHECK(ballFound && floorFound);
}

// 삼각형 hit 재질(PH7b3): complex trace가 띠 1에 맞으면 슬롯 1 재질이다.
TEST(PhysicsMaterial_TriangleHitMaterial) {
    MaterialScene scene;
    REQUIRE(scene.scene);
    BodyMaterial table[2];
    table[0].source = MaterialAsset;
    table[1].source = OtherMaterialAsset;
    table[1].surfaceType = BallSurface;
    table[1].friction = 0.25;
    table[1].restitution = 0.5;
    const BodyShapeElement ground[] = {StripsElement(scene.allocator, 2, !RuntimeMeshes)};
    REQUIRE(!scene.Add(ground, Vec3d::Zero(), BodyMotion::Static, BodyMaterial{}, nullptr, table)
                 .IsNull());
    QueryParams params;
    params.traceComplex = true;
    params.returnPhysicalMaterial = true;
    const Vec3d above(0.0, 1.5 * StripWidth, TraceHeight);
    HitResult hit;
    REQUIRE(scene.scene->TraceLine(
        above, above - Vec3d(0.0, 0.0, 2.0 * TraceHeight),
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic)), params,
        TraceMode::First, &hit, nullptr));
    CHECK(hit.physicalMaterial == OtherMaterialAsset && hit.surfaceType == BallSurface);
    // 계수도 그 슬롯 재질이다(Plume PUR18).
    CHECK(hit.friction == 0.25 && hit.restitution == 0.5);
}

// 접촉 마찰 결합: 마찰 0·Min 재질 바닥과 기본 재질 상자는 Min(장면 기본 Average보다 크다)이라 결합
// 0이고 속도를 잃지 않는다. 마찰 0·Average 재질 바닥이면 결합 (0.7 + 0)/2이고 감속은 μ g t다.
// Max(1.0, 0.7)이면 1.0으로 더 빨리 멈춘다.
TEST(PhysicsMaterial_ContactFrictionCombine) {
    const BodyMaterial fallback;
    const double frictionless = SlideSpeedAfter(WithSource(0.0, CombineMode::Min), fallback);
    CHECK(math::Abs(frictionless - SlideSpeed) <= FrictionlessTolerance);

    const double seconds = SlideSteps * static_cast<double>(StepSeconds);
    const double averaged = SlideSpeedAfter(WithSource(0.0, CombineMode::Average), fallback);
    const double expectedAverage =
        SlideSpeed - 0.5 * DefaultPhysicalMaterialFriction * Gravity * seconds;
    CHECK(math::Abs(averaged - expectedAverage) <=
          DecelerationTolerance * (SlideSpeed - expectedAverage));

    const double gripped = SlideSpeedAfter(WithSource(1.0, CombineMode::Max), fallback);
    const double expectedMax = math::Max(SlideSpeed - 1.0 * Gravity * seconds, 0.0);
    CHECK(math::Abs(gripped - expectedMax) <= DecelerationTolerance * SlideSpeed);
    CHECK(gripped < averaged);
}

// 질량: 밀도 2·거듭제곱 1 재질의 상자 질량은 부피 × 밀도다(거듭제곱 없음). SetBodyMaterial로 기본
// 재질로 돌리면 UE 기본(밀도 1, 거듭제곱 0.75) 질량이다. weld 자식 부분은 자기 재질 질량이다.
TEST(PhysicsMaterial_DensityAndMassPower) {
    MaterialScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement cube[] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    BodyMaterial dense;
    dense.density = DenseDensity;
    dense.raiseMassToPower = LinearPower;
    uint32 tag = 0;
    const PhysicsBodyHandle body = scene.Add(cube, Vec3d::Zero(), BodyMotion::Dynamic, dense, &tag);
    REQUIRE(!body.IsNull());
    const double volume = CubeVolumeFactor * BoxHalf * BoxHalf * BoxHalf;
    const double denseMass = volume * DenseDensity * KilogramsPerGram;
    CHECK(math::Abs(scene.Read(body).mass - denseMass) <= MassTolerance * denseMass);

    const ObjectHandle component{FakeRegistry, tag, FakeGeneration};
    scene.scene->SetBodyMaterial(body, component, BodyMaterial{});
    const double defaultMass =
        deterministic::Pow(volume * DefaultPhysicalMaterialDensity * KilogramsPerGram,
                           DefaultPhysicalMaterialRaiseMassToPower);
    CHECK(math::Abs(scene.Read(body).mass - defaultMass) <= MassTolerance * defaultMass);

    // weld 자식(밀도 3·거듭제곱 1)의 질량을 더한다(루트는 기본 재질).
    BodyMaterial child;
    child.density = ChildDensity;
    child.raiseMassToPower = LinearPower;
    BodyWeldDesc weld;
    weld.component = ObjectHandle{FakeRegistry, ChildTag, FakeGeneration};
    weld.actor = weld.component;
    weld.geometry = cube;
    weld.relative.translation = Vec3d(ChildOffsetHalves * BoxHalf, 0.0, 0.0);
    weld.material = child;
    REQUIRE(scene.scene->WeldBody(body, weld));
    const double childMass = volume * ChildDensity * KilogramsPerGram;
    CHECK(math::Abs(scene.Read(body).mass - (defaultMass + childMass)) <=
          MassTolerance * (defaultMass + childMass));
    // 자식 부분 재질만 바꾼다.
    scene.scene->SetBodyMaterial(body, weld.component, dense);
    CHECK(math::Abs(scene.Read(body).mass - (defaultMass + denseMass)) <=
          MassTolerance * (defaultMass + denseMass));
}

// 공유 hull: 같은 점 원천의 hull body라도 재질 밀도가 다르면 공유 항목이 둘이다(밀도는 안쪽 hull
// 값).
TEST(PhysicsMaterial_SharedHullPerDensity) {
    if constexpr (ROCKS_BUILD_RELEASE != 0) {
        return;
    }

    MaterialScene scene;
    REQUIRE(scene.scene);
    auto points = SharedPtr<ConvexHullPoints>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(points);
    for (int corner = 0; corner < 8; ++corner) {
        REQUIRE(points.Value()->points.TryPushBack(Vec3d((corner & 1) != 0 ? BoxHalf : -BoxHalf,
                                                         (corner & 2) != 0 ? BoxHalf : -BoxHalf,
                                                         (corner & 4) != 0 ? BoxHalf : -BoxHalf)));
    }

    const BodyShapeElement hull[] = {BodyShapeElement::Convex(points.Value())};
    BodyMaterial dense;
    dense.density = DenseDensity;
    REQUIRE(!scene.Add(hull, Vec3d::Zero(), BodyMotion::Dynamic, BodyMaterial{}).IsNull());
    REQUIRE(
        !scene.Add(hull, Vec3d(Spacing, 0.0, 0.0), BodyMotion::Dynamic, BodyMaterial{}).IsNull());
    CHECK(scene.scene->Stats().sharedShapes == 1);
    REQUIRE(!scene.Add(hull, Vec3d(2.0 * Spacing, 0.0, 0.0), BodyMotion::Dynamic, dense).IsNull());
    CHECK(scene.scene->Stats().sharedShapes == 2);
}

} // namespace physics_material_tests_file
