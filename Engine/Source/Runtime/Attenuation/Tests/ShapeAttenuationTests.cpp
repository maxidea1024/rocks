#include <Attenuation/AttenuationModule.h>
#include <Attenuation/ShapeAttenuationSettings.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 모양 감쇠 시험이다(Docs/Design/InputActions 10.2절, IA12a). 기대값은 UE 식을 손으로 계산한
// 것이다. 소리 쪽 이름으로 부르는 같은 계산은 EngineAudio의 AudioAttenuationTests가 본다.
using namespace rocks;
namespace shape_attenuation_tests_file {

namespace {

bool Near(float actual, float expected, float tolerance = 1.0e-5f) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

ShapeAttenuation Linear(AttenuationShape shape, const Vec3& extents) noexcept {
    ShapeAttenuation attenuation;
    attenuation.shape = shape;
    attenuation.shapeExtents = extents;
    attenuation.distance.falloffDistance = 1000.0f;
    return attenuation;
}

float At(const ShapeAttenuation& attenuation, const Vec3d& point,
         const Quatd& rotation = Quatd::Identity(), float scale = 1.0f) noexcept {
    return EvaluateShapeAttenuation(attenuation, point, Vec3d(), rotation, scale);
}

Quatd QuarterTurn(const Vec3d& axis) noexcept {
    auto made = Quatd::TryFromAxisAngle(axis, math::Pi<double> / 2.0);
    return made ? made.Value() : Quatd::Identity();
}

bool Rejected(const ShapeAttenuation& attenuation) noexcept {
    const Result<void> valid = ValidateShapeAttenuation(attenuation);
    return !valid && valid.Error() == ErrorCode::InvalidArgument;
}

} // namespace

// 모양 넷의 안쪽, falloff 안, falloff 밖과 회전이다.
TEST(ShapeAttenuation_Shapes) {
    const ShapeAttenuation sphere = Linear(AttenuationShape::Sphere, Vec3(400.0f, 0.0f, 0.0f));
    CHECK(Near(At(sphere, Vec3d(100.0, 0.0, 0.0)), 1.0f));
    CHECK(Near(At(sphere, Vec3d(900.0, 0.0, 0.0)), 0.5f));
    CHECK(Near(At(sphere, Vec3d(1500.0, 0.0, 0.0)), 0.0f));
    CHECK(Near(At(sphere, Vec3d(900.0, 0.0, 0.0), Quatd::Identity(), 0.5f), 0.75f));

    const ShapeAttenuation box = Linear(AttenuationShape::Box, Vec3(100.0f, 0.0f, 0.0f));
    CHECK(Near(At(box, Vec3d(0.0, 600.0, 0.0)), 0.4f));
    CHECK(Near(At(box, Vec3d(0.0, 600.0, 0.0), QuarterTurn(Vec3d(0.0, 0.0, 1.0))), 0.5f, 1.0e-4f));
    CHECK(Near(At(box, Vec3d(0.0, 1100.0, 0.0)), 0.0f));

    const ShapeAttenuation capsule = Linear(AttenuationShape::Capsule, Vec3(500.0f, 100.0f, 0.0f));
    CHECK(Near(At(capsule, Vec3d(0.0, 0.0, 300.0)), 1.0f));
    CHECK(Near(At(capsule, Vec3d(300.0, 0.0, 0.0)), 0.8f));
    CHECK(Near(At(capsule, Vec3d(300.0, 0.0, 0.0), QuarterTurn(Vec3d(0.0, 1.0, 0.0))), 1.0f,
               1.0e-4f));

    ShapeAttenuation cone = Linear(AttenuationShape::Cone, Vec3(1000.0f, 30.0f, 30.0f));
    CHECK(Near(At(cone, Vec3d(500.0, 0.0, 0.0)), 1.0f));
    CHECK(Near(At(cone, Vec3d(-400.0, 0.0, 0.0)), 0.0f));
    CHECK(Near(At(cone, Vec3d()), 1.0f));
    cone.coneSphereRadius = 300.0f;
    cone.coneSphereFalloffDistance = 200.0f;
    CHECK(Near(At(cone, Vec3d(-400.0, 0.0, 0.0)), 0.5f));
}

// 큰 월드에서도 두 자리의 차이만 본다.
TEST(ShapeAttenuation_LargeCoordinates) {
    const ShapeAttenuation sphere = Linear(AttenuationShape::Sphere, Vec3(400.0f, 0.0f, 0.0f));
    const Vec3d source(5.0e8, -3.0e8, 1.0e6);
    CHECK(Near(EvaluateShapeAttenuation(sphere, source + Vec3d(900.0, 0.0, 0.0), source,
                                        Quatd::Identity(), 1.0f),
               0.5f));
}

// 모양 밖에서 들리는 거리와 모양의 반경이다.
TEST(ShapeAttenuation_FalloffDistanceAndRadius) {
    constexpr float WorldDistance = 100000.0f;
    ShapeAttenuation box = Linear(AttenuationShape::Box, Vec3(100.0f, 300.0f, 200.0f));
    CHECK(ShapeRadius(box) == 300.0f);
    CHECK(MaxFalloffDistance(box, WorldDistance) == 1000.0f);
    CHECK(MaxFalloffDistance(box, 500.0f) == 500.0f);
    box.distance.distanceScale = 2.0f;
    CHECK(MaxFalloffDistance(box, WorldDistance) == 500.0f);
    box.distance.distanceScale = 1.0f;
    box.distance.model = audio::DistanceAttenuationModel::NaturalSound;
    box.distance.naturalSoundFalloffMode = audio::NaturalSoundFalloffMode::Hold;
    CHECK(MaxFalloffDistance(box, WorldDistance) == WorldDistance);

    CHECK(ShapeRadius(Linear(AttenuationShape::Capsule, Vec3(50.0f, 80.0f, 0.0f))) == 80.0f);
    CHECK(ShapeRadius(Linear(AttenuationShape::Cone, Vec3(70.0f, 90.0f, 30.0f))) == 70.0f);
}

// 계산할 수 없는 값은 모두 거부하고, 경계값은 받는다.
TEST(ShapeAttenuation_Validate) {
    const ShapeAttenuation valid = Linear(AttenuationShape::Cone, Vec3(0.0f, 180.0f, 180.0f));
    CHECK(ValidateShapeAttenuation(valid));
    CHECK(ValidateShapeAttenuation(ShapeAttenuation{}));

    const float notFinite = platform::PlatformMath::Infinity<float>();
    for (const float bad : {-1.0f, notFinite}) {
        for (float ShapeAttenuation::* field :
             {&ShapeAttenuation::coneOffset, &ShapeAttenuation::coneSphereRadius,
              &ShapeAttenuation::coneSphereFalloffDistance}) {
            ShapeAttenuation changed = valid;
            changed.*field = bad;
            CHECK(Rejected(changed));
        }

        for (float Vec3::* axis : {&Vec3::x, &Vec3::y, &Vec3::z}) {
            ShapeAttenuation changed = valid;
            changed.shapeExtents.*axis = bad;
            CHECK(Rejected(changed));
        }

        ShapeAttenuation changed = valid;
        changed.distance.falloffDistance = bad;
        CHECK(Rejected(changed));
        changed = valid;
        changed.distance.distanceScale = bad;
        CHECK(Rejected(changed));
    }

    ShapeAttenuation changed = valid;
    changed.shapeExtents.y = 181.0f;
    CHECK(Rejected(changed));
    // 각도의 상한은 원뿔에만 있다.
    changed.shape = AttenuationShape::Box;
    CHECK(ValidateShapeAttenuation(changed));
    changed = valid;
    changed.distance.naturalSoundAttenuationDb = 1.0f;
    CHECK(Rejected(changed));
    changed = valid;
    changed.shape = static_cast<AttenuationShape>(4);
    CHECK(Rejected(changed));
    changed = valid;
    changed.distance.model = static_cast<audio::DistanceAttenuationModel>(6);
    CHECK(Rejected(changed));
    changed = valid;
    changed.distance.naturalSoundFalloffMode = static_cast<audio::NaturalSoundFalloffMode>(3);
    CHECK(Rejected(changed));
}

// 저장하는 설정의 기본값은 UE와 같고, View는 모든 필드와 커브를 넘긴다.
TEST(ShapeAttenuation_SettingsView) {
    SystemAllocator allocator;
    ShapeAttenuationSettings settings(allocator);
    CHECK(settings.model == AttenuationModel::Linear);
    CHECK(settings.shape == AttenuationShape::Sphere);
    CHECK(settings.shapeExtents.x == 400.0f);
    CHECK(settings.falloffDistance == 3600.0f);
    CHECK(settings.naturalSoundAttenuationDb == -60.0f);
    CHECK(settings.naturalSoundFalloffMode == NaturalFalloffMode::Continues);
    CHECK(Near(At(settings.View(), Vec3d(2200.0, 0.0, 0.0)), 0.5f));

    settings.model = AttenuationModel::Custom;
    settings.shape = AttenuationShape::Cone;
    settings.shapeExtents = Vec3(1.0f, 2.0f, 3.0f);
    settings.coneOffset = 4.0f;
    settings.coneSphereRadius = 5.0f;
    settings.coneSphereFalloffDistance = 6.0f;
    settings.falloffDistance = 7.0f;
    settings.naturalSoundAttenuationDb = -8.0f;
    settings.naturalSoundFalloffMode = NaturalFalloffMode::Silent;
    const ShapeAttenuation view = settings.View();
    CHECK(view.distance.model == audio::DistanceAttenuationModel::Custom);
    CHECK(view.shape == AttenuationShape::Cone);
    CHECK(view.shapeExtents.x == 1.0f);
    CHECK(view.shapeExtents.y == 2.0f);
    CHECK(view.shapeExtents.z == 3.0f);
    CHECK(view.coneOffset == 4.0f);
    CHECK(view.coneSphereRadius == 5.0f);
    CHECK(view.coneSphereFalloffDistance == 6.0f);
    CHECK(view.distance.falloffDistance == 7.0f);
    CHECK(view.distance.naturalSoundAttenuationDb == -8.0f);
    CHECK(view.distance.naturalSoundFalloffMode == audio::NaturalSoundFalloffMode::Silent);
    CHECK(view.customCurve == &settings.customCurve);
}

// 사용자 커브: 거리를 falloff로 나눈 자리를 읽고 [0, 1]로 자른다. 키가 없거나 커브가 없으면 0이다.
TEST(ShapeAttenuation_CustomCurveAndCopy) {
    SystemAllocator allocator;
    ShapeAttenuationSettings settings(allocator);
    settings.model = AttenuationModel::Custom;
    settings.shapeExtents = Vec3();
    settings.falloffDistance = 1000.0f;
    CHECK(At(settings.View(), Vec3d(500.0, 0.0, 0.0)) == 0.0f);

    const auto first = settings.customCurve.TryAddKey(0.0f, 2.0f);
    REQUIRE(first);
    REQUIRE(settings.customCurve.TrySetKeyInterp(first.Value(), CurveInterp::Linear));
    REQUIRE(settings.customCurve.TryAddKey(1.0f, -1.0f));
    CHECK(Near(At(settings.View(), Vec3d(500.0, 0.0, 0.0)), 0.5f));
    CHECK(Near(At(settings.View(), Vec3d(100.0, 0.0, 0.0)), 1.0f));
    CHECK(Near(At(settings.View(), Vec3d(900.0, 0.0, 0.0)), 0.0f));
    ShapeAttenuation withoutCurve = settings.View();
    withoutCurve.customCurve = nullptr;
    CHECK(At(withoutCurve, Vec3d(500.0, 0.0, 0.0)) == 0.0f);

    // 사본은 커브까지 깊고, 할당에 실패하면 받는 쪽이 그대로다.
    {
        test::NFailAllocator failing(allocator);
        failing.FailFromAttempt(1);
        ShapeAttenuationSettings target(failing);
        target.coneOffset = 9.0f;
        CHECK(!target.TryCopyFrom(settings));
        CHECK(target.coneOffset == 9.0f);
        CHECK(target.model == AttenuationModel::Linear);
        CHECK(target.customCurve.KeyCount() == 0);
    }

    ShapeAttenuationSettings copy(allocator);
    copy.coneOffset = 9.0f;
    REQUIRE(copy.TryCopyFrom(settings));
    settings.customCurve.Reset();
    CHECK(copy.coneOffset == 0.0f);
    CHECK(Near(At(copy.View(), Vec3d(500.0, 0.0, 0.0)), 0.5f));
}

} // namespace shape_attenuation_tests_file
