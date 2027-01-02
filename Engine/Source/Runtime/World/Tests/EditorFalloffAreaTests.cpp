#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <World/Editor/EditorFalloffArea.h>
#include <World/Primitives/ShapeLineList.h>

// 고른 컴포넌트의 감쇠 범위 선 시험이다(Docs/Design/InputActions 10.7절). 모양마다의 선 수와 원뿔의
// 세부는 EngineAudio의 AttenuationAreaTests가 같은 함수로 본다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace editor_falloff_area_tests_file {

namespace {

constexpr Color Outer(255, 153, 0);
constexpr Color Inner(216, 130, 0);
constexpr double Tolerance = 1.0e-3;
constexpr Vec3d Place(100.0, -50.0, 20.0);

// color 선이 Place에서 axis 쪽으로 가장 멀리 간 거리다. 선이 없으면 음수다.
double Reach(const EditorFalloffArea& area, const Quatd& rotation, Color color,
             const Vec3d& axis) noexcept {
    SystemAllocator allocator;
    ShapeLineList lines(allocator);
    AppendEditorFalloffArea(lines, area, Place, rotation);
    double reach = -1.0;
    for (const ShapeLine& line : lines.Lines()) {
        if (line.color == color) {
            reach = math::Max(
                reach, math::Max(Dot(line.start - Place, axis), Dot(line.end - Place, axis)));
        }
    }

    return reach;
}

bool IsNear(double left, double right) noexcept {
    return math::Abs(left - right) <= Tolerance;
}

} // namespace

TEST(EditorFalloffArea_ShapesReachTheirFalloff) {
    const Vec3d axisX(1.0, 0.0, 0.0);
    const Vec3d axisY(0.0, 1.0, 0.0);
    const Vec3d axisZ(0.0, 0.0, 1.0);
    const Quatd turned = Rotator(0.0, 90.0, 0.0).ToQuaternion();
    EditorFalloffArea area;
    area.falloffDistance = 10.0f;
    area.extents = Vec3(50.0f, 20.0f, 30.0f);
    CHECK(IsNear(Reach(area, turned, Inner, axisX), 50.0));
    CHECK(IsNear(Reach(area, turned, Outer, axisX), 60.0));

    // yaw 90도라 상자의 x가 world의 y로 간다.
    area.shape = EditorFalloffShape::Box;
    CHECK(IsNear(Reach(area, turned, Inner, axisY), 50.0));
    CHECK(IsNear(Reach(area, turned, Outer, axisX), 30.0));

    area.shape = EditorFalloffShape::Capsule;
    CHECK(IsNear(Reach(area, turned, Inner, axisZ), 50.0));
    CHECK(IsNear(Reach(area, turned, Outer, axisZ), 60.0));

    // 원뿔은 회전한 앞쪽으로 길이만큼 간다.
    area.shape = EditorFalloffShape::Cone;
    CHECK(IsNear(Reach(area, turned, Inner, axisY), 50.0));
    CHECK(IsNear(Reach(area, turned, Outer, axisY), 60.0));

    // 약해지는 거리가 없으면 바깥 색 하나다.
    area.shape = EditorFalloffShape::Sphere;
    area.falloffDistance = 0.0f;
    CHECK(IsNear(Reach(area, turned, Outer, axisX), 50.0));
    CHECK(Reach(area, turned, Inner, axisX) < 0.0);
}

} // namespace editor_falloff_area_tests_file

#endif
