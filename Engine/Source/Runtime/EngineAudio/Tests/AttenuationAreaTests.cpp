#include "../Private/AttenuationArea.h"

#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <World/Primitives/ShapeLineList.h>

// 고른 소리의 감쇠 모양 선 시험이다(Docs/Design/AudioSystem 3.63.14절 5): 네 모양의 선 수와 크기,
// falloff가 없을 때 한 번만 그리는지, 회전을 따르는지를 본다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace attenuation_area_tests_file {

using engine_audio_detail::AppendAttenuationArea;
using engine_audio_detail::AttenuationAreaOf;

namespace {

constexpr Color Outer(255, 153, 0);
constexpr Color Inner(216, 130, 0);
constexpr double Tolerance = 1.0e-3;
constexpr Vec3d Place(100.0, -50.0, 20.0);
constexpr usize BoxLines = 12;
// 옆선 16, 끝 구면의 호 둘(10개씩), 테두리 16이다.
constexpr usize ConeLines = 16 + 2 * 10 + 16;
// 변 25개의 원 둘, 그 반의 반원 넷, 옆선 넷이다.
constexpr usize CapsuleLines = 25 * 2 + 12 * 4 + 4;
// 반경 64 아래는 변 16개다.
constexpr usize SmallSphereLines = 16 * 3;

bool IsNear(double left, double right) noexcept {
    return math::Abs(left - right) <= Tolerance;
}

struct AreaLines {
    AreaLines(const SoundAttenuation& attenuation, const Quatd& rotation = Quatd::Identity())
        : lines(allocator) {
        AppendAttenuationArea(lines, AttenuationAreaOf(attenuation), Place, rotation);
    }

    usize Count(Color color) const noexcept {
        usize count = 0;
        for (const ShapeLine& line : lines.Lines()) {
            count += line.color == color ? 1 : 0;
        }

        return count;
    }

    // color 선이 center에서 axis 쪽으로 가장 멀리 간 거리다.
    double Reach(Color color, const Vec3d& axis, const Vec3d& center = Place) const noexcept {
        double reach = -1.0e30;
        for (const ShapeLine& line : lines.Lines()) {
            if (line.color == color) {
                reach = math::Max(
                    reach, math::Max(Dot(line.start - center, axis), Dot(line.end - center, axis)));
            }
        }

        return reach;
    }

    SystemAllocator allocator;
    ShapeLineList lines;
};

SoundAttenuation Shape(SoundAttenuationShape shape, const Vec3& extents, float falloff) noexcept {
    SoundAttenuation attenuation;
    attenuation.shape = shape;
    attenuation.shapeExtents = extents;
    attenuation.distance.falloffDistance = falloff;
    return attenuation;
}

const Vec3d AxisX(1.0, 0.0, 0.0);
const Vec3d AxisY(0.0, 1.0, 0.0);
const Vec3d AxisZ(0.0, 0.0, 1.0);

} // namespace

TEST(EngineAudio_AttenuationAreaSphere) {
    const AreaLines both(Shape(SoundAttenuationShape::Sphere, Vec3(40.0f, 0.0f, 0.0f), 20.0f));
    CHECK(both.Count(Inner) == SmallSphereLines && both.Count(Outer) == SmallSphereLines);
    CHECK(both.lines.Lines().Size() == SmallSphereLines * 2);
    CHECK(IsNear(both.Reach(Inner, AxisX), 40.0) && IsNear(both.Reach(Outer, AxisX), 60.0));

    const AreaLines one(Shape(SoundAttenuationShape::Sphere, Vec3(40.0f, 0.0f, 0.0f), 0.0f));
    CHECK(one.Count(Outer) == SmallSphereLines && one.Count(Inner) == 0);
    CHECK(IsNear(one.Reach(Outer, AxisZ), 40.0));

    // 구의 원은 회전을 따르지 않는다.
    const AreaLines turned(Shape(SoundAttenuationShape::Sphere, Vec3(40.0f, 0.0f, 0.0f), 0.0f),
                           Rotator(0.0, 45.0, 0.0).ToQuaternion());
    CHECK((turned.lines.Lines()[0].start - (Place + AxisX * 40.0)).Length() <= Tolerance);

    // 안쪽 반경이 0이면 바깥만 있다. 둘 다 0이면 없다.
    const AreaLines edge(Shape(SoundAttenuationShape::Sphere, Vec3(), 20.0f));
    CHECK(edge.Count(Outer) == SmallSphereLines && edge.Count(Inner) == 0);
    const AreaLines none(Shape(SoundAttenuationShape::Sphere, Vec3(), 0.0f));
    CHECK(none.lines.Lines().IsEmpty());
}

TEST(EngineAudio_AttenuationAreaBox) {
    // yaw 90도라 상자의 x가 world의 y로 간다.
    const Quatd turned = Rotator(0.0, 90.0, 0.0).ToQuaternion();
    const AreaLines box(Shape(SoundAttenuationShape::Box, Vec3(10.0f, 20.0f, 30.0f), 5.0f), turned);
    CHECK(box.Count(Inner) == BoxLines && box.Count(Outer) == BoxLines);
    CHECK(IsNear(box.Reach(Inner, AxisX), 20.0) && IsNear(box.Reach(Inner, AxisY), 10.0));
    CHECK(IsNear(box.Reach(Inner, AxisZ), 30.0) && IsNear(box.Reach(Outer, AxisZ), 35.0));
}

TEST(EngineAudio_AttenuationAreaCapsule) {
    // x가 반 높이, y가 반경이다.
    const AreaLines capsule(Shape(SoundAttenuationShape::Capsule, Vec3(50.0f, 20.0f, 0.0f), 10.0f));
    CHECK(capsule.Count(Inner) == CapsuleLines && capsule.Count(Outer) == CapsuleLines);
    CHECK(IsNear(capsule.Reach(Inner, AxisZ), 50.0) && IsNear(capsule.Reach(Inner, AxisX), 20.0));
    CHECK(IsNear(capsule.Reach(Outer, AxisZ), 60.0) && IsNear(capsule.Reach(Outer, AxisX), 30.0));
}

TEST(EngineAudio_AttenuationAreaCone) {
    SoundAttenuation cone = Shape(SoundAttenuationShape::Cone, Vec3(100.0f, 30.0f, 15.0f), 50.0f);
    cone.coneOffset = 25.0f;
    const AreaLines both(cone);
    CHECK(both.Count(Inner) == ConeLines && both.Count(Outer) == ConeLines);
    // 꼭짓점은 뒤로 물러나고, 앞 끝은 그대로다.
    CHECK(IsNear(both.Reach(Inner, AxisX), 100.0) && IsNear(both.Reach(Outer, AxisX), 150.0));
    CHECK(IsNear(both.Reach(Inner, -AxisX), 25.0));
    CHECK(IsNear(both.Reach(Inner, AxisY), 125.0 * math::Sin(math::DegreesToRadians(30.0))));
    CHECK(IsNear(both.Reach(Outer, AxisY), 175.0 * math::Sin(math::DegreesToRadians(45.0))));

    // 각만 벌어져도 둘이고, 아무것도 없으면 하나다.
    cone.distance.falloffDistance = 0.0f;
    CHECK(AreaLines(cone).Count(Inner) == ConeLines);
    cone.shapeExtents.z = 0.0f;
    const AreaLines one(cone);
    CHECK(one.Count(Outer) == ConeLines && one.Count(Inner) == 0);

    // 꼭짓점의 구가 더해진다.
    cone.coneSphereRadius = 30.0f;
    cone.coneSphereFalloffDistance = 10.0f;
    const AreaLines sphere(cone);
    CHECK(sphere.Count(Outer) == ConeLines + SmallSphereLines);
    CHECK(sphere.Count(Inner) == SmallSphereLines);
    CHECK(IsNear(sphere.Reach(Inner, AxisZ, Place - AxisX * 25.0), 30.0));
}

} // namespace attenuation_area_tests_file

#endif
