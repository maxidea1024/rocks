#include <PlumeTestFixtures/PlumeHandSystem.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Math/Float16.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeBoundsCalculator.h>
#include <Plume/PlumeBoundsCalculatorKind.h>
#include <Plume/PlumeBoundsMode.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeEmitterBoundsCalculators.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeId.h>
#include <TestSupport/Test.h>

#include <math.h>

// PU5e3 경계 시험이다(Docs/Design/Plume/08-Simulation/08.19-Pu5eSpaceAndBounds.ko.md
// 8.19.4·8.19.5절).
// PlumeBounds 연산, 계산기 다섯의 기대 함수(열 없음 기본값·0 가까운 크기·half 음수·NaN 행 차례·
// Mesh 길이와 offset), 이미터 경계 우선순위, 세계 공간 Dynamic의 WorldToLocal, Programmable 경고,
// 시스템 경계 합치기(snap·float 배율·모두 무효 ±1), 실행 중 고정 경계, 활성화 경계를 본다. 기대값은
// 스펙 식을 이 파일에서 다시 계산한다(bit 비교).
namespace plume_bounds_tests_file {

using namespace rocks;
using namespace plume_hand_test;

constexpr int32 SpawnPerFrame = 2;
constexpr float BoundsDelta = 0.25f;
constexpr double SpriteDefault = static_cast<double>(PlumeBoundsDefaultSpriteSize);
constexpr const char* ProgrammableTemplate =
    "Emitter {Name} in system {System} uses programmable bounds but nothing sets them; set fixed "
    "bounds on the system";

// UE FMath::Min·Max(a <= b ? a : b) — 기대 함수가 NaN 차례를 UE와 같게 본다.
float UeMin(float a, float b) noexcept {
    return a <= b ? a : b;
}

float UeMax(float a, float b) noexcept {
    return a >= b ? a : b;
}

double UeMinD(double a, double b) noexcept {
    return a <= b ? a : b;
}

double UeMaxD(double a, double b) noexcept {
    return a >= b ? a : b;
}

bool SameDouble(double a, double b) noexcept {
    return platform::BitCast<uint64>(a) == platform::BitCast<uint64>(b);
}

bool SameVec(const Vec3d& a, const Vec3d& b) noexcept {
    return SameDouble(a.x, b.x) && SameDouble(a.y, b.y) && SameDouble(a.z, b.z);
}

bool SameBounds(const PlumeBounds& a, const PlumeBounds& b) noexcept {
    return a.valid == b.valid && (!a.valid || (SameVec(a.min, b.min) && SameVec(a.max, b.max)));
}

PlumeBounds Box(double minValue, double maxValue) noexcept {
    return PlumeBounds::FromMinMax(Vec3d(minValue, minValue, minValue),
                                   Vec3d(maxValue, maxValue, maxValue));
}

// 시험 입자 데이터다(layout에 열을 더하고 Begin → 값 쓰기 → Finish).
struct TestParticles {
    void Add(StringView name, PlumeTypeId type) noexcept {
        Need(static_cast<bool>(layout.AddVariable(name, type)), "Plume bounds layout");
    }

    ParticleBuffer& Begin(int32 rows) noexcept {
        count = rows;
        Need(static_cast<bool>(set.Init(layout)), "Plume bounds set init");
        Need(static_cast<bool>(set.BeginSimulate()), "Plume bounds begin");
        Need(static_cast<bool>(set.Allocate(rows)), "Plume bounds allocate");
        return *set.DestinationData();
    }

    void Finish() noexcept {
        set.SetDestinationCount(count);
        set.EndSimulate();
    }

    PlumeDataSetVariable Variable(StringView name) const noexcept {
        auto found = layout.FindVariable(name);
        Need(static_cast<bool>(found), "Plume bounds variable is missing");
        return layout.Variable(found.Value());
    }

    float* Floats(ParticleBuffer& buffer, StringView name, uint32 component) const noexcept {
        return buffer.FloatComponent(Variable(name).floatStart + component);
    }

    uint16* Halves(ParticleBuffer& buffer, StringView name, uint32 component) const noexcept {
        return buffer.HalfComponent(Variable(name).halfStart + component);
    }

    PlumeBounds Calculate(Span<const PlumeBoundsCalculator> descriptors,
                          const Transform& transform = Transform(),
                          bool localSpace = false) const noexcept {
        PlumeEmitterBoundsCalculators calculators;
        Need(static_cast<bool>(calculators.Bind(descriptors, layout)), "Plume bounds bind");
        return calculators.Calculate(*set.CurrentData(), count, transform, localSpace);
    }

    PlumeDataSetLayout layout;
    ParticleSet set;
    int32 count = 0;
};

// 위치 열(Particles.Position) 세 행을 쓴다.
void WritePositions(const TestParticles& particles, ParticleBuffer& buffer,
                    const float (&rows)[3][3]) noexcept {
    for (uint32 component = 0; component < 3; ++component) {
        float* column = particles.Floats(buffer, "Particles.Position", component);
        for (int32 row = 0; row < 3; ++row) {
            column[row] = rows[row][component];
        }
    }
}

// 기대 함수: 행 차례 UE Min·Max로 위치 min·max 상자를 만든다(시작 ±FLT_MAX).
PlumeBounds ExpectPositionBox(const float (&rows)[3][3]) noexcept {
    float minimum[3];
    float maximum[3];
    for (uint32 component = 0; component < 3; ++component) {
        minimum[component] = NumericLimits<float>::Max();
        maximum[component] = -NumericLimits<float>::Max();
        for (int32 row = 0; row < 3; ++row) {
            minimum[component] = UeMin(minimum[component], rows[row][component]);
            maximum[component] = UeMax(maximum[component], rows[row][component]);
        }
    }

    return PlumeBounds::FromMinMax(Vec3d(minimum[0], minimum[1], minimum[2]),
                                   Vec3d(maximum[0], maximum[1], maximum[2]));
}

PlumeBoundsCalculator Calculator(PlumeBoundsCalculatorKind kind) noexcept {
    PlumeBoundsCalculator calculator;
    calculator.kind = kind;
    return calculator;
}

constexpr float Positions[3][3] = {{1.0f, -2.0f, 3.0f}, {-4.0f, 5.0f, 0.5f}, {2.0f, 0.25f, -6.0f}};

// PlumeBounds: 무효 합치기는 그대로, 합치기는 성분 min·max, 확장·중심·반 크기, TransformBy는 UE
// 식(중심 변환 + 반 크기 절댓값 행 합), 잘못된 경계(NaN·무한·min > max) 판정.
TEST(Plume_BoundsOperations) {
    PlumeBounds bounds;
    CHECK(!bounds.valid);
    CHECK(bounds.IsWellFormed());
    bounds.Merge(PlumeBounds());
    CHECK(!bounds.valid);
    bounds.Merge(PlumeBounds::FromMinMax(Vec3d(1.0, 2.0, 3.0), Vec3d(4.0, 5.0, 6.0)));
    CHECK(SameBounds(bounds, PlumeBounds::FromMinMax(Vec3d(1.0, 2.0, 3.0), Vec3d(4.0, 5.0, 6.0))));
    bounds.Merge(PlumeBounds::FromMinMax(Vec3d(-1.0, 3.0, 3.5), Vec3d(2.0, 7.0, 5.0)));
    CHECK(SameBounds(bounds, PlumeBounds::FromMinMax(Vec3d(-1.0, 2.0, 3.0), Vec3d(4.0, 7.0, 6.0))));
    bounds.Merge(PlumeBounds());
    CHECK(SameBounds(bounds, PlumeBounds::FromMinMax(Vec3d(-1.0, 2.0, 3.0), Vec3d(4.0, 7.0, 6.0))));
    CHECK(SameVec(bounds.Center(), Vec3d(1.5, 4.5, 4.5)));
    CHECK(SameVec(bounds.Extent(), Vec3d(2.5, 2.5, 1.5)));
    CHECK(SameBounds(bounds.ExpandedBy(0.5),
                     PlumeBounds::FromMinMax(Vec3d(-1.5, 1.5, 2.5), Vec3d(4.5, 7.5, 6.5))));
    CHECK(!PlumeBounds().ExpandedBy(1.0).valid);
    CHECK(!PlumeBounds().TransformedBy(Mat4d::Identity()).valid);

    // scale(2,3,4) 뒤 이동(10,0,0): [-1,1]³ → [8,12]×[-3,3]×[-4,4].
    const Mat4d scaled =
        Mat4d::Scale(Vec3d(2.0, 3.0, 4.0)) * Mat4d::Translation(Vec3d(10.0, 0.0, 0.0));
    CHECK(SameBounds(Box(-1.0, 1.0).TransformedBy(scaled),
                     PlumeBounds::FromMinMax(Vec3d(8.0, -3.0, -4.0), Vec3d(12.0, 3.0, 4.0))));
    // z축 90도(x → y, y → −x): 중심 (2,3,4) → (−3,2,4), 반 크기 1 그대로.
    const Mat4d rotated = Mat4d::FromRows(Vec4d(0.0, 1.0, 0.0, 0.0), Vec4d(-1.0, 0.0, 0.0, 0.0),
                                          Vec4d(0.0, 0.0, 1.0, 0.0), Vec4d(0.0, 0.0, 0.0, 1.0));
    CHECK(SameBounds(
        PlumeBounds::FromMinMax(Vec3d(1.0, 2.0, 3.0), Vec3d(3.0, 4.0, 5.0)).TransformedBy(rotated),
        PlumeBounds::FromMinMax(Vec3d(-4.0, 1.0, 3.0), Vec3d(-2.0, 3.0, 5.0))));

    const double nan = static_cast<double>(platform::BitCast<float>(QuietNaNBits));
    const double infinity = static_cast<double>(platform::BitCast<float>(InfinityBits));
    CHECK(Box(-1.0, 1.0).IsWellFormed());
    CHECK(Box(2.0, 2.0).IsWellFormed());
    CHECK(!PlumeBounds::FromMinMax(Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 1.0)).IsWellFormed());
    CHECK(!PlumeBounds::FromMinMax(Vec3d(nan, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0)).IsWellFormed());
    CHECK(!PlumeBounds::FromMinMax(Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, infinity, 1.0)).IsWellFormed());
}

// Sprite: 크기 열 없으면 50, 있으면 x·y 최대, 0에 가까우면 1, 음수 최대면 최소 확장 1e-4, 타입이
// 틀린 열(float)은 없는 것과 같다. Ribbon: 너비 열 최대(없으면 50).
TEST(Plume_BoundsCalculatorSpriteRibbon) {
    const PlumeBoundsCalculator sprite[] = {Calculator(PlumeBoundsCalculatorKind::Sprite)};
    const PlumeBoundsCalculator ribbon[] = {Calculator(PlumeBoundsCalculatorKind::Ribbon)};
    const PlumeBounds box = ExpectPositionBox(Positions);
    {
        TestParticles particles;
        particles.Add("Particles.Position", PlumeTypes::Position);
        WritePositions(particles, particles.Begin(3), Positions);
        particles.Finish();
        CHECK(SameBounds(particles.Calculate(sprite), box.ExpandedBy(SpriteDefault)));
        CHECK(SameBounds(particles.Calculate(ribbon), box.ExpandedBy(SpriteDefault)));
    }

    struct SizeCase {
        float x[3];
        float y[3];
        float expand;
    };

    const SizeCase cases[] = {
        {{3.0f, 9.0f, 1.0f}, {2.0f, 4.0f, 11.0f}, 11.0f},
        {{0.0f, 0.0f, 0.0f}, {0.0f, 1.0e-9f, 0.0f}, 1.0f},
        {{-3.0f, -9.0f, -1.0f}, {-2.0f, -4.0f, -5.0f}, PlumeBoundsMinExpand},
    };
    for (const SizeCase& item : cases) {
        TestParticles particles;
        particles.Add("Particles.Position", PlumeTypes::Position);
        particles.Add("Particles.SpriteSize", PlumeTypes::Vec2);
        particles.Add("Particles.RibbonWidth", PlumeTypes::Float);
        ParticleBuffer& buffer = particles.Begin(3);
        WritePositions(particles, buffer, Positions);
        for (int32 row = 0; row < 3; ++row) {
            particles.Floats(buffer, "Particles.SpriteSize", 0)[row] = item.x[row];
            particles.Floats(buffer, "Particles.SpriteSize", 1)[row] = item.y[row];
            particles.Floats(buffer, "Particles.RibbonWidth", 0)[row] = item.y[row];
        }

        particles.Finish();
        CHECK(SameBounds(particles.Calculate(sprite), box.ExpandedBy(item.expand)));
        CHECK(SameBounds(particles.Calculate(ribbon), box.ExpandedBy(item.expand)));
    }

    TestParticles wrongType;
    wrongType.Add("Particles.Position", PlumeTypes::Position);
    wrongType.Add("Particles.SpriteSize", PlumeTypes::Float);
    ParticleBuffer& buffer = wrongType.Begin(3);
    WritePositions(wrongType, buffer, Positions);
    for (int32 row = 0; row < 3; ++row) {
        wrongType.Floats(buffer, "Particles.SpriteSize", 0)[row] = 7.0f;
    }

    wrongType.Finish();
    CHECK(SameBounds(wrongType.Calculate(sprite), box.ExpandedBy(SpriteDefault)));
}

// NaN 행 차례(UE Min·Max): x 행 [1, NaN, 3]이면 min·max 모두 3이다. 위치 열이 없으면 무효, 행이
// 없으면 무효, 계산기가 둘이면 합친다.
TEST(Plume_BoundsCalculatorNaNAndMerge) {
    const float nan = platform::BitCast<float>(QuietNaNBits);
    const float rows[3][3] = {{1.0f, 0.0f, 0.0f}, {nan, 2.0f, 1.0f}, {3.0f, -1.0f, 4.0f}};
    const PlumeBoundsCalculator sprite[] = {Calculator(PlumeBoundsCalculatorKind::Sprite)};
    TestParticles particles;
    particles.Add("Particles.Position", PlumeTypes::Position);
    particles.Add("Particles.LightRadius", PlumeTypes::Float);
    ParticleBuffer& buffer = particles.Begin(3);
    WritePositions(particles, buffer, rows);
    for (int32 row = 0; row < 3; ++row) {
        particles.Floats(buffer, "Particles.LightRadius", 0)[row] = 80.0f;
    }

    particles.Finish();
    const PlumeBounds bounds = particles.Calculate(sprite);
    CHECK(SameBounds(bounds, ExpectPositionBox(rows).ExpandedBy(SpriteDefault)));
    CHECK(bounds.min.x == 3.0 - SpriteDefault);
    CHECK(bounds.max.x == 3.0 + SpriteDefault);

    PlumeBoundsCalculator light = Calculator(PlumeBoundsCalculatorKind::Light);
    light.positionAttribute = "Particles.Position";
    light.radiusAttribute = "Particles.LightRadius";
    const PlumeBoundsCalculator both[] = {sprite[0], light};
    PlumeBounds merged = ExpectPositionBox(rows).ExpandedBy(SpriteDefault);
    merged.Merge(ExpectPositionBox(rows).ExpandedBy(80.0));
    CHECK(SameBounds(particles.Calculate(both), merged));

    PlumeEmitterBoundsCalculators empty;
    CHECK(empty.IsEmpty());
    PlumeEmitterBoundsCalculators bound;
    REQUIRE(
        static_cast<bool>(bound.Bind(Span<const PlumeBoundsCalculator>(sprite), particles.layout)));
    CHECK(!bound.IsEmpty());
    CHECK(!bound.Calculate(*particles.set.CurrentData(), 0, Transform(), false).valid);

    TestParticles noPosition;
    noPosition.Add("Particles.Age", PlumeTypes::Float);
    noPosition.Begin(3);
    noPosition.Finish();
    CHECK(!noPosition.Calculate(sprite).valid);
}

// half 열(PUD146 5): 위치·크기·너비를 half로 두면 float로 바꿔 비교한다(음수가 int16 비교처럼
// 뒤집히지 않는다).
TEST(Plume_BoundsCalculatorHalf) {
    const float rows[3][3] = {{-2.5f, 4.0f, -0.5f}, {-8.0f, -1.0f, 2.0f}, {1.5f, -6.0f, -3.0f}};
    const float sizes[3] = {-2.0f, -0.5f, 6.0f};
    TestParticles particles;
    particles.Add("Particles.Position", PlumeTypes::HalfVec3);
    particles.Add("Particles.SpriteSize", PlumeTypes::HalfVec2);
    particles.Add("Particles.RibbonWidth", PlumeTypes::Half);
    ParticleBuffer& buffer = particles.Begin(3);
    for (uint32 component = 0; component < 3; ++component) {
        for (int32 row = 0; row < 3; ++row) {
            particles.Halves(buffer, "Particles.Position", component)[row] =
                platform::PlatformMath::FloatToHalf(rows[row][component]);
        }
    }

    for (int32 row = 0; row < 3; ++row) {
        const uint16 size = platform::PlatformMath::FloatToHalf(sizes[row]);
        particles.Halves(buffer, "Particles.SpriteSize", 0)[row] = size;
        particles.Halves(buffer, "Particles.SpriteSize", 1)[row] =
            platform::PlatformMath::FloatToHalf(-sizes[row]);
        particles.Halves(buffer, "Particles.RibbonWidth", 0)[row] = size;
    }

    particles.Finish();
    const PlumeBounds box = ExpectPositionBox(rows);
    CHECK(SameBounds(box, PlumeBounds::FromMinMax(Vec3d(-8.0, -6.0, -3.0), Vec3d(1.5, 4.0, 2.0))));
    const PlumeBoundsCalculator sprite[] = {Calculator(PlumeBoundsCalculatorKind::Sprite)};
    const PlumeBoundsCalculator ribbon[] = {Calculator(PlumeBoundsCalculatorKind::Ribbon)};
    CHECK(SameBounds(particles.Calculate(sprite), box.ExpandedBy(6.0)));
    CHECK(SameBounds(particles.Calculate(ribbon), box.ExpandedBy(6.0)));
}

// Mesh: extent × 최대 scale의 유클리드 길이로 넓히고, offset은 세계 공간이면 로컬 offset을 회전·
// scale해 세계 offset과 큰 쪽, 로컬 공간이면 세계 offset을 역회전 × 안전 역수 scale(0 성분 → 0).
TEST(Plume_BoundsCalculatorMesh) {
    TestParticles particles;
    particles.Add("Particles.Position", PlumeTypes::Position);
    particles.Add("Particles.Scale", PlumeTypes::Vec3);
    ParticleBuffer& buffer = particles.Begin(3);
    WritePositions(particles, buffer, Positions);
    const float scales[3][3] = {{2.0f, 0.5f, 0.25f}, {1.0f, 1.0f, 0.5f}, {-3.0f, 0.75f, 0.1f}};
    for (uint32 component = 0; component < 3; ++component) {
        for (int32 row = 0; row < 3; ++row) {
            particles.Floats(buffer, "Particles.Scale", component)[row] = scales[row][component];
        }
    }

    particles.Finish();
    PlumeBoundsCalculator mesh = Calculator(PlumeBoundsCalculatorKind::Mesh);
    mesh.meshExtents = Vec3d(1.0, 2.0, 3.0);
    mesh.maxLocalMeshOffset = Vec3d(1.0, 0.25, 0.0);
    mesh.maxWorldMeshOffset = Vec3d(0.5, 0.5, 0.5);
    const PlumeBoundsCalculator descriptors[] = {mesh};
    Transform transform;
    transform.rotation = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.6);
    transform.scale = Vec3d(2.0, 0.0, 4.0);
    const PlumeBounds box = ExpectPositionBox(Positions);
    const Vec3d maxScale(2.0f, 1.0f, 0.5f);
    const float size =
        UeMax(PlumeBoundsMinExpand, static_cast<float>((mesh.meshExtents * maxScale).Length()));
    const auto expect = [&](const Vec3d& offset) noexcept {
        PlumeBounds expected = box;
        expected.max =
            Vec3d(UeMaxD(box.max.x, box.max.x + offset.x), UeMaxD(box.max.y, box.max.y + offset.y),
                  UeMaxD(box.max.z, box.max.z + offset.z));
        expected.min =
            Vec3d(UeMinD(box.min.x, box.min.x - offset.x), UeMinD(box.min.y, box.min.y - offset.y),
                  UeMinD(box.min.z, box.min.z - offset.z));
        return expected.ExpandedBy(size);
    };

    // 세계 공간: RotateVector(로컬 offset × scale)과 세계 offset의 성분 최대.
    const Vec3d local = transform.rotation.RotateVector(mesh.maxLocalMeshOffset * transform.scale);
    const Vec3d worldOffset(UeMaxD(mesh.maxWorldMeshOffset.x, local.x),
                            UeMaxD(mesh.maxWorldMeshOffset.y, local.y),
                            UeMaxD(mesh.maxWorldMeshOffset.z, local.z));
    CHECK(SameBounds(particles.Calculate(descriptors, transform, false), expect(worldOffset)));

    // 로컬 공간: UnrotateVector(세계 offset) × 안전 역수(y scale 0 → 0).
    const Vec3d unrotated = transform.rotation.UnrotateVector(mesh.maxWorldMeshOffset) *
                            Vec3d(1.0 / 2.0, 0.0, 1.0 / 4.0);
    const Vec3d localOffset(UeMaxD(mesh.maxLocalMeshOffset.x, unrotated.x),
                            UeMaxD(mesh.maxLocalMeshOffset.y, unrotated.y),
                            UeMaxD(mesh.maxLocalMeshOffset.z, unrotated.z));
    CHECK(SameBounds(particles.Calculate(descriptors, transform, true), expect(localOffset)));

    // scale 열이 없으면 최대 scale 1이다.
    TestParticles plain;
    plain.Add("Particles.Position", PlumeTypes::Position);
    WritePositions(plain, plain.Begin(3), Positions);
    plain.Finish();
    PlumeBoundsCalculator bare = Calculator(PlumeBoundsCalculatorKind::Mesh);
    bare.meshExtents = Vec3d(3.0, 4.0, 0.0);
    const PlumeBoundsCalculator bareDescriptors[] = {bare};
    CHECK(SameBounds(plain.Calculate(bareDescriptors), box.ExpandedBy(5.0)));
}

// Light: 반경 열 최대 × radiusScale(열 없으면 속성 기본 100), 위치 이름이 없으면 무효. Decal:
// 크기 열 성분 최대의 절댓값 중 최대(열 없으면 위치 상자 그대로).
TEST(Plume_BoundsCalculatorLightDecal) {
    TestParticles particles;
    particles.Add("Particles.Position", PlumeTypes::Position);
    particles.Add("Particles.MyRadius", PlumeTypes::Float);
    particles.Add("Particles.MySize", PlumeTypes::Vec3);
    ParticleBuffer& buffer = particles.Begin(3);
    WritePositions(particles, buffer, Positions);
    const float radii[3] = {3.0f, 7.0f, 5.0f};
    const float sizes[3][3] = {{-10.0f, 1.0f, -1.0f}, {-3.0f, 2.0f, -8.0f}, {-4.0f, 0.5f, -2.0f}};
    for (int32 row = 0; row < 3; ++row) {
        particles.Floats(buffer, "Particles.MyRadius", 0)[row] = radii[row];
        for (uint32 component = 0; component < 3; ++component) {
            particles.Floats(buffer, "Particles.MySize", component)[row] = sizes[row][component];
        }
    }

    particles.Finish();
    const PlumeBounds box = ExpectPositionBox(Positions);
    PlumeBoundsCalculator light = Calculator(PlumeBoundsCalculatorKind::Light);
    light.positionAttribute = "Particles.Position";
    light.radiusAttribute = "Particles.MyRadius";
    light.radiusScale = 2.0f;
    const PlumeBoundsCalculator lights[] = {light};
    CHECK(SameBounds(particles.Calculate(lights), box.ExpandedBy(14.0)));
    light.radiusAttribute = "Particles.Missing";
    const PlumeBoundsCalculator defaultLights[] = {light};
    CHECK(SameBounds(particles.Calculate(defaultLights), box.ExpandedBy(200.0)));
    light.positionAttribute = StringView();
    const PlumeBoundsCalculator noPosition[] = {light};
    CHECK(!particles.Calculate(noPosition).valid);

    // x 최대 −3 → 3, y 최대 2, z 최대 −1 → 1: 3으로 넓힌다.
    PlumeBoundsCalculator decal = Calculator(PlumeBoundsCalculatorKind::Decal);
    decal.positionAttribute = "Particles.Position";
    decal.sizeAttribute = "Particles.MySize";
    const PlumeBoundsCalculator decals[] = {decal};
    CHECK(SameBounds(particles.Calculate(decals), box.ExpandedBy(3.0)));
    decal.sizeAttribute = StringView();
    const PlumeBoundsCalculator bareDecals[] = {decal};
    CHECK(SameBounds(particles.Calculate(bareDecals), box));
}

// 손 조립 시스템 도우미다(positions — 입자 Particles.Position = HandPosition).
HandOptions BoundsOptions(bool secondEmitter = false) noexcept {
    HandOptions options;
    options.spawnInfo = true;
    options.positions = true;
    options.secondEmitter = secondEmitter;
    options.secondEmitterColumn = EmitterStateVariable; // B도 A.ExecutionState로 돈다
    options.lifetime = 100.0f;
    return options;
}

void MakeBoundsSystem(PlumeCompiledSystemData& data, bool secondEmitter = false) noexcept {
    MakeSystem(data, BoundsOptions(secondEmitter));
    if (secondEmitter) {
        // 이미터 B도 A의 생성 정보 열로 입자를 만든다.
        Need(static_cast<bool>(
                 data.emitters[1].spawnInfos.TryPushBack(data.emitters[0].spawnInfos[0])),
             "Plume bounds spawn info");
    }
}

// kind 기본값이 Sprite이므로 기본 생성 하나로 Sprite 계산기를 만든다.
const PlumeBoundsCalculator SpriteCalculators[1] = {};

void SetSpawn(PlumeSystemInstance& instance, int32 count) noexcept {
    Need(static_cast<bool>(instance.Users().SetInt("User.SpawnCount", count)),
         "Plume bounds spawn count");
}

Transform OwnerTransform() noexcept {
    Transform transform;
    transform.translation = Vec3d(100.0, 200.0, -300.0);
    transform.rotation = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.5);
    transform.scale = Vec3d(2.0, 1.0, 0.5);
    return transform;
}

// 최대 dt clamp는 끈다(BoundsDelta 0.25를 그대로 쓴다 — 8.20.2절).
PlumeBatchTickArgs BoundsArgs() noexcept {
    PlumeBatchTickArgs args;
    args.limitDeltaTime = false;
    return args;
}

void TickBounds(PlumeSystemBatch& batch, float& time,
                PlumeBatchTickArgs args = BoundsArgs()) noexcept {
    time += BoundsDelta;
    args.worldDeltaTime = BoundsDelta;
    args.deltaTime = BoundsDelta;
    args.time = time;
    args.realTime = time;
    Need(static_cast<bool>(batch.Tick(args)), "Plume bounds tick failed");
}

// 기대 함수: 입자가 모두 HandPosition이면 Sprite 경계는 그 점을 50 넓힌 상자다.
PlumeBounds ExpectSpriteParticles() noexcept {
    const Vec3d point(HandPosition[0], HandPosition[1], HandPosition[2]);
    return PlumeBounds::FromMinMax(point, point).ExpandedBy(SpriteDefault);
}

PlumeBounds Centered(const Vec3d& center, const Vec3d& extent) noexcept {
    return PlumeBounds::FromMinMax(center - extent, center + extent);
}

// 기대 함수: 시스템 경계 합치기(8.19.4절 — 동적은 snap·배율, 고정은 배율, 모두 무효면 ±1).
PlumeBounds ExpectSystemBounds(const PlumeBounds& dynamicBounds, const PlumeBounds& fixedBounds,
                               const PlumeBatchTickArgs& args) noexcept {
    PlumeBounds local;
    if (dynamicBounds.valid) {
        Vec3d extent = dynamicBounds.Extent();
        if (args.boundsDynamicSnap > 1.0f) {
            const double snap = static_cast<double>(args.boundsDynamicSnap);
            extent = Vec3d(ceil(extent.x / snap) * snap, ceil(extent.y / snap) * snap,
                           ceil(extent.z / snap) * snap);
        }

        local.Merge(Centered(dynamicBounds.Center(),
                             extent * static_cast<double>(args.boundsDynamicExpand)));
    }

    if (fixedBounds.valid) {
        local.Merge(Centered(fixedBounds.Center(),
                             fixedBounds.Extent() * static_cast<double>(args.boundsFixedExpand)));
    }

    return local.valid ? local : Box(-1.0, 1.0);
}

// 세계 공간 Dynamic: 계산기 경계(tile 상대 세계)를 소유자 WorldToLocal로 옮기고 동적 표시를 켠다.
// 로컬 공간은 그대로, 계산기가 없거나 입자가 없으면 무효다. 시스템 경계는 동적 합치기(1.1f).
TEST(Plume_EmitterBoundsDynamic) {
    PlumeCompiledSystemData data;
    MakeBoundsSystem(data);
    for (const bool localSpace : {false, true}) {
        HandSettings hand(data);
        hand.emitters[0].localSpace = localSpace;
        hand.emitters[0].boundsCalculators = Span<const PlumeBoundsCalculator>(SpriteCalculators);
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        REQUIRE(static_cast<bool>(instance->SetTransform(OwnerTransform())));
        float time = 0.0f;
        TickBounds(*batch, time);
        // 첫 tick: User.SpawnCount 0이라 입자가 없다(경계 무효 → 시스템 ±1).
        CHECK(!instance->Emitter(0).Bounds().valid);
        CHECK(!instance->Emitter(0).BoundsDynamic());
        CHECK(SameBounds(instance->LocalBounds(), Box(-1.0, 1.0)));
        SetSpawn(*instance, SpawnPerFrame);
        TickBounds(*batch, time);
        REQUIRE(instance->Emitter(0).NumParticles() == SpawnPerFrame);
        const PlumeBounds particles = ExpectSpriteParticles();
        const PlumeBounds expected =
            localSpace ? particles
                       : particles.TransformedBy(Mat4d(instance->Frame().ownerWorldToLocal));
        CHECK(instance->Emitter(0).BoundsDynamic());
        CHECK(SameBounds(instance->Emitter(0).Bounds(), expected));
        CHECK(SameBounds(instance->LocalBounds(),
                         ExpectSystemBounds(expected, PlumeBounds(), BoundsArgs())));
    }

    HandSettings bare(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(bare.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, SpawnPerFrame);
    float time = 0.0f;
    TickBounds(*batch, time);
    REQUIRE(instance->Emitter(0).NumParticles() == SpawnPerFrame);
    CHECK(!instance->Emitter(0).Bounds().valid);
    CHECK(SameBounds(instance->LocalBounds(), Box(-1.0, 1.0)));
}

// 이미터 우선순위(8.19.4절): 실행 중 이미터 고정 → 시스템 고정 → Fixed 모드(무효면 ±100) →
// Dynamic. 실행 중 고정 경계는 재설정 모드마다 남고, 무효 경계로 지운다. 범위 밖 index·잘못된
// 경계는 InvalidArgument다.
TEST(Plume_EmitterBoundsPriority) {
    PlumeCompiledSystemData data;
    MakeBoundsSystem(data);
    const PlumeBounds custom = PlumeBounds::FromMinMax(Vec3d(-5.0, 0.0, 1.0), Vec3d(5.0, 2.0, 9.0));
    {
        HandSettings hand(data);
        hand.emitters[0].boundsMode = PlumeBoundsMode::Fixed;
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        float time = 0.0f;
        TickBounds(*batch, time);
        CHECK(SameBounds(instance->Emitter(0).Bounds(), Box(-100.0, 100.0)));
        CHECK(!instance->Emitter(0).BoundsDynamic());
        CHECK(SameBounds(instance->LocalBounds(),
                         ExpectSystemBounds(PlumeBounds(), Box(-100.0, 100.0), BoundsArgs())));
    }

    {
        HandSettings hand(data);
        hand.emitters[0].boundsMode = PlumeBoundsMode::Fixed;
        hand.emitters[0].fixedBounds = custom;
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        float time = 0.0f;
        TickBounds(*batch, time);
        CHECK(SameBounds(instance->Emitter(0).Bounds(), custom));
    }

    {
        HandSettings hand(data);
        hand.emitters[0].boundsCalculators = Span<const PlumeBoundsCalculator>(SpriteCalculators);
        hand.settings.fixedBounds = Box(-30.0, 30.0);
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        CHECK(SameBounds(instance->LocalBounds(), Box(-30.0, 30.0))); // 활성화 경계
        SetSpawn(*instance, SpawnPerFrame);
        float time = 0.0f;
        TickBounds(*batch, time);
        CHECK(SameBounds(instance->Emitter(0).Bounds(), Box(-30.0, 30.0)));
        CHECK(!instance->Emitter(0).BoundsDynamic());
        CHECK(SameBounds(instance->LocalBounds(), Box(-30.0, 30.0)));
        // 실행 중 이미터 고정 경계가 시스템 고정보다 먼저다(시스템 경계는 시스템 고정 그대로).
        REQUIRE(static_cast<bool>(instance->SetEmitterFixedBounds(0, custom)));
        TickBounds(*batch, time);
        CHECK(SameBounds(instance->Emitter(0).Bounds(), custom));
        CHECK(SameBounds(instance->LocalBounds(), Box(-30.0, 30.0)));
    }

    HandSettings hand(data);
    hand.emitters[0].boundsCalculators = Span<const PlumeBoundsCalculator>(SpriteCalculators);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, SpawnPerFrame);
    REQUIRE(static_cast<bool>(instance->SetEmitterFixedBounds(0, custom)));
    float time = 0.0f;
    for (const PlumeResetMode mode :
         {PlumeResetMode::ResetSystem, PlumeResetMode::ResetAll, PlumeResetMode::ReInit}) {
        TickBounds(*batch, time);
        CHECK(SameBounds(instance->Emitter(0).Bounds(), custom));
        CHECK(SameBounds(instance->LocalBounds(),
                         ExpectSystemBounds(PlumeBounds(), custom, BoundsArgs())));
        REQUIRE(static_cast<bool>(instance->Activate(mode)));
    }

    TickBounds(*batch, time);
    CHECK(SameBounds(instance->Emitter(0).Bounds(), custom));
    // 지우면 Dynamic으로 돌아간다.
    REQUIRE(static_cast<bool>(instance->SetEmitterFixedBounds(0, PlumeBounds())));
    TickBounds(*batch, time);
    CHECK(instance->Emitter(0).BoundsDynamic());
    CHECK(SameBounds(instance->Emitter(0).Bounds(), ExpectSpriteParticles().TransformedBy(Mat4d(
                                                        instance->Frame().ownerWorldToLocal))));
    // 실행 중 시스템 고정 경계는 시스템 경계만 바로 정하고, 지우면 합치기로 돌아간다.
    REQUIRE(static_cast<bool>(instance->SetSystemFixedBounds(Box(-7.0, 7.0))));
    TickBounds(*batch, time);
    CHECK(SameBounds(instance->LocalBounds(), Box(-7.0, 7.0)));
    // 이미터 경계는 그대로 Dynamic이다(UE — 이미터 시스템 고정 경계는 InitEmitters가 시스템
    // 설정에서만 정한다).
    CHECK(instance->Emitter(0).BoundsDynamic());
    CHECK(SameBounds(instance->Emitter(0).Bounds(), ExpectSpriteParticles().TransformedBy(Mat4d(
                                                        instance->Frame().ownerWorldToLocal))));
    REQUIRE(static_cast<bool>(instance->SetSystemFixedBounds(PlumeBounds())));
    TickBounds(*batch, time);
    CHECK(instance->Emitter(0).BoundsDynamic());

    const double nan = static_cast<double>(platform::BitCast<float>(QuietNaNBits));
    const PlumeBounds inverted =
        PlumeBounds::FromMinMax(Vec3d(1.0, 1.0, 1.0), Vec3d(0.0, 0.0, 0.0));
    const PlumeBounds broken = PlumeBounds::FromMinMax(Vec3d(nan, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    CHECK(instance->SetEmitterFixedBounds(1, custom).Error() == ErrorCode::InvalidArgument);
    CHECK(instance->SetEmitterFixedBounds(-1, custom).Error() == ErrorCode::InvalidArgument);
    CHECK(instance->SetEmitterFixedBounds(0, inverted).Error() == ErrorCode::InvalidArgument);
    CHECK(instance->SetEmitterFixedBounds(0, broken).Error() == ErrorCode::InvalidArgument);
    CHECK(instance->SetSystemFixedBounds(inverted).Error() == ErrorCode::InvalidArgument);
    CHECK(instance->SetSystemFixedBounds(broken).Error() == ErrorCode::InvalidArgument);
    TickBounds(*batch, time);
    CHECK(instance->Emitter(0).BoundsDynamic());

    // 설정의 잘못된 고정 경계는 묶음 만들기가 거절한다.
    HandSettings badSystem(data);
    badSystem.settings.fixedBounds = inverted;
    CHECK(PlumeSystemBatch::Create(badSystem.settings).Error() == ErrorCode::InvalidArgument);
    HandSettings badEmitter(data);
    badEmitter.emitters[0].boundsMode = PlumeBoundsMode::Fixed;
    badEmitter.emitters[0].fixedBounds = broken;
    CHECK(PlumeSystemBatch::Create(badEmitter.settings).Error() == ErrorCode::InvalidArgument);
}

// Programmable: 경계를 쓰는 것이 없으면 경고 한 번(여러 tick에도)이고 경계는 무효다. 시스템 고정
// 경계가 있으면 경고하지 않는다.
TEST(Plume_EmitterBoundsProgrammable) {
    PlumeCompiledSystemData data;
    MakeBoundsSystem(data);
    for (const bool systemFixed : {false, true}) {
        HandSettings hand(data);
        hand.emitters[0].boundsMode = PlumeBoundsMode::Programmable;
        if (systemFixed) {
            hand.settings.fixedBounds = Box(-4.0, 4.0);
        }

        BatchLogs logs;
        LogInstallScope installed(logs.logs);
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        float time = 0.0f;
        for (int32 frame = 0; frame < 3; ++frame) {
            TickBounds(*batch, time);
        }

        CHECK(logs.Count(ProgrammableTemplate) == (systemFixed ? 0u : 1u));
        CHECK(instance->Emitter(0).Bounds().valid == systemFixed);
        CHECK(SameBounds(instance->LocalBounds(), systemFixed ? Box(-4.0, 4.0) : Box(-1.0, 1.0)));
    }
}

// 시스템 합치기: 동적(A — Sprite)과 고정(B — Fixed)을 나눠 넓힌 뒤 합친다. snap > 1이면 동적
// 반 크기를 올림하고, 배율은 float tick 인자(1.1f를 double로)다.
TEST(Plume_SystemBoundsMerge) {
    PlumeCompiledSystemData data;
    MakeBoundsSystem(data, true);
    const PlumeBounds fixedB =
        PlumeBounds::FromMinMax(Vec3d(40.0, -3.0, 0.0), Vec3d(60.0, 3.0, 8.0));
    HandSettings hand(data);
    hand.emitters[0].boundsCalculators = Span<const PlumeBoundsCalculator>(SpriteCalculators);
    hand.emitters[0].localSpace = true;
    hand.emitters[1].boundsMode = PlumeBoundsMode::Fixed;
    hand.emitters[1].fixedBounds = fixedB;
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, SpawnPerFrame);
    float time = 0.0f;
    TickBounds(*batch, time);
    const PlumeBounds dynamicA = ExpectSpriteParticles();
    CHECK(SameBounds(instance->Emitter(0).Bounds(), dynamicA));
    CHECK(SameBounds(instance->Emitter(1).Bounds(), fixedB));
    CHECK(SameBounds(instance->LocalBounds(), ExpectSystemBounds(dynamicA, fixedB, BoundsArgs())));
    CHECK(static_cast<double>(PlumeDefaultBoundsDynamicExpand) != 1.1);

    PlumeBatchTickArgs args = BoundsArgs();
    args.boundsDynamicSnap = 16.0f;
    args.boundsDynamicExpand = 1.5f;
    args.boundsFixedExpand = 2.0f;
    TickBounds(*batch, time, args);
    CHECK(SameBounds(instance->LocalBounds(), ExpectSystemBounds(dynamicA, fixedB, args)));
    // snap 1 이하는 올림하지 않는다.
    args.boundsDynamicSnap = 1.0f;
    TickBounds(*batch, time, args);
    CHECK(SameBounds(instance->LocalBounds(), ExpectSystemBounds(dynamicA, fixedB, args)));
}

// 활성화 경계(UE InitEmitters — ReInit만): 원점 상자에 켜진 Fixed 이미터 고정 경계를 합치고
// (Disabled 이미터는 뺀다), ResetAll·ResetSystem은 지난 시스템 경계를 남긴다. ResetAll은 이미터
// 경계를 지운다.
TEST(Plume_SystemBoundsActivation) {
    const PlumeBounds fixedA =
        PlumeBounds::FromMinMax(Vec3d(10.0, 5.0, -2.0), Vec3d(20.0, 6.0, 4.0));
    PlumeCompiledSystemData data;
    MakeBoundsSystem(data, true);
    {
        HandSettings hand(data);
        hand.emitters[0].boundsMode = PlumeBoundsMode::Fixed;
        hand.emitters[0].fixedBounds = fixedA;
        hand.emitters[1].boundsMode = PlumeBoundsMode::Fixed; // 무효 → ±100
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        PlumeBounds expected = Box(0.0, 0.0);
        expected.Merge(fixedA);
        expected.Merge(Box(-100.0, 100.0));
        CHECK(SameBounds(instance->LocalBounds(), expected));
    }

    {
        HandSettings hand(data);
        hand.emitters[0].boundsMode = PlumeBoundsMode::Fixed;
        hand.emitters[0].fixedBounds = fixedA;
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        PlumeBounds expected = Box(0.0, 0.0);
        expected.Merge(fixedA);
        CHECK(SameBounds(instance->LocalBounds(), expected));
    }

    PlumeCompiledSystemData disabledData;
    HandOptions disabled = BoundsOptions();
    disabled.firstEnabled = false;
    MakeSystem(disabledData, disabled);
    {
        HandSettings hand(disabledData);
        hand.emitters[0].boundsMode = PlumeBoundsMode::Fixed;
        hand.emitters[0].fixedBounds = fixedA;
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        CHECK(SameBounds(instance->LocalBounds(), Box(0.0, 0.0)));
        // tick할 이미터가 없으면 시스템 경계도 그대로다(UE Tick_Concurrent).
        REQUIRE(static_cast<bool>(instance->SetSystemFixedBounds(Box(-9.0, 9.0))));
        float time = 0.0f;
        TickBounds(*batch, time);
        CHECK(SameBounds(instance->LocalBounds(), Box(0.0, 0.0)));
    }

    HandSettings hand(data);
    hand.emitters[0].boundsCalculators = Span<const PlumeBoundsCalculator>(SpriteCalculators);
    hand.emitters[0].localSpace = true;
    hand.emitters[1].boundsMode = PlumeBoundsMode::Fixed;
    hand.emitters[1].fixedBounds = fixedA;
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, SpawnPerFrame);
    float time = 0.0f;
    TickBounds(*batch, time);
    const PlumeBounds ticked = instance->LocalBounds();
    CHECK(SameBounds(ticked, ExpectSystemBounds(ExpectSpriteParticles(), fixedA, BoundsArgs())));
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetAll)));
    CHECK(SameBounds(instance->LocalBounds(), ticked));
    CHECK(!instance->Emitter(0).Bounds().valid);
    CHECK(!instance->Emitter(0).BoundsDynamic());
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetSystem)));
    CHECK(SameBounds(instance->LocalBounds(), ticked));
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ReInit)));
    PlumeBounds initial = Box(0.0, 0.0);
    initial.Merge(fixedA);
    CHECK(SameBounds(instance->LocalBounds(), initial));
}

} // namespace plume_bounds_tests_file
