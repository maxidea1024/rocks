// Physics 모듈 PH7a1 물리 재질 시험이다(Docs/Design/PhysicsModule 7.1.31절): 접촉 마찰 결합(두
// 재질 결합 방식의 큰 값, 기본 재질은 장면 설정), 밀도·질량 거듭제곱이 질량에, SetBodyMaterial이
// 질량·마찰을 바꿈, weld 부분 재질, 공유 hull이 밀도별 항목.
#include "../Private/JoltBodyBuild.h"
#include "../Private/JoltPhysicsScene.h"
#include "PhysicsBodyFixture.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Physics/PhysicsSettings.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Physics/BodyMaterial.h>
#include <World/Physics/BodyWeldDesc.h>
#include <World/Physics/ConvexHullPoints.h>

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

// 원천 에셋이 있는 재질(결합 방식을 재질 값으로 쓴다)의 표지 id다.
constexpr AssetId MaterialAsset{Guid{0x504d415445524941ull, 1}};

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
                          const BodyMaterial& material, uint32* tag = nullptr) noexcept {
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = elements;
        desc.worldTransform.translation = at;
        desc.motion = motion;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        desc.material = material;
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

        const double vertical = scene.Read(dropped).linearVelocity.z;
        if (vertical < 0.0) {
            falling = -vertical;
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

// 컴포넌트 전달: 등록 전에 둔 재질(밀도 2·거듭제곱 1)로 body가 만들어지고, 등록 뒤 기본 재질로
// 바꾸면 질량이 기본 재질 값이 된다.
TEST(PhysicsMaterial_ComponentSetBodyMaterial) {
    BodyWorldFixture fixture;
    REQUIRE(fixture.registered && fixture.world && fixture.world->Initialize() &&
            fixture.world->BeginPlay());
    BodyMaterial dense;
    dense.density = DenseDensity;
    dense.raiseMassToPower = LinearPower;
    const ObjectHandle box = fixture.SpawnShape<BoxComponent>([&](BoxComponent& shape) noexcept {
        (void)shape.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
        shape.SetSimulatePhysics(true);
        shape.SetBodyMaterial(dense);
    });
    REQUIRE(!box.IsNull());
    const double volume = CubeVolumeFactor * BoxHalf * BoxHalf * BoxHalf;
    const double denseMass = volume * DenseDensity * KilogramsPerGram;
    CHECK(math::Abs(fixture.Kinematics(box).mass - denseMass) <= MassTolerance * denseMass);
    REQUIRE(fixture.world->With<PrimitiveComponent>(box, [](PrimitiveComponent& shape) noexcept {
        shape.SetBodyMaterial(BodyMaterial{});
        return Result<void>::Success();
    }));
    const double defaultMass =
        deterministic::Pow(volume * DefaultPhysicalMaterialDensity * KilogramsPerGram,
                           DefaultPhysicalMaterialRaiseMassToPower);
    CHECK(math::Abs(fixture.Kinematics(box).mass - defaultMass) <= MassTolerance * defaultMass);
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
