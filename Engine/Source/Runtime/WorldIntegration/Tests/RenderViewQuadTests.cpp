#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Curves/TangentCurve.h>
#include <RenderData/RenderViewQuad.h>
#include <TestSupport/Test.h>
#include <math.h>

// 카메라를 보는 사각형의 정점 식 시험이다(Docs/Design/EngineRuntime 48.3절). 셰이더가 하는 대로
// 정점을 월드로 되돌려, 화면의 축과 견준다.
using namespace rocks;
using namespace rocks::render;
namespace render_view_quad_tests_file {

namespace {

constexpr double Tolerance = 1.0e-3;

enum Corner : uint32 {
    TopLeft = 0,
    BottomLeft = 1,
    TopRight = 2,
    BottomRight = 3
};

bool IsNear(const Vec3d& left, const Vec3d& right, double tolerance = Tolerance) noexcept {
    return (left - right).Length() <= tolerance;
}

RenderViewQuad QuadOf(float halfHeight, float halfWidth) noexcept {
    RenderViewQuad quad;
    quad.halfHeight = halfHeight;
    quad.halfWidth = halfWidth;
    return quad;
}

// yaw와 pitch로 도는 카메라다.
RenderViewQuadView ViewAt(const Vec3d& location, double pitch, double yaw) noexcept {
    const Quatd rotation = Rotator<double>(pitch, yaw, 0.0).ToQuaternion();
    RenderViewQuadView view;
    view.cameraLocation = location;
    view.forward = rotation.RotateVector(Vec3d(1.0, 0.0, 0.0));
    view.right = rotation.RotateVector(Vec3d(0.0, 1.0, 0.0));
    view.up = rotation.RotateVector(Vec3d(0.0, 0.0, 1.0));
    return view;
}

Mat4d ObjectAt(const Vec3d& location, const Rotator<double>& rotation,
               const Vec3d& scale) noexcept {
    const Quatd turn = rotation.ToQuaternion();
    Mat4d matrix = Mat4d::Scale(scale);
    Mat4d rotated;
    const Vec3d axes[3] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
    for (int axis = 0; axis < 3; ++axis) {
        const Vec3d row = turn.RotateVector(axes[axis]);
        rotated.SetRow(axis, Vec4d(row.x, row.y, row.z, 0.0));
    }

    return matrix * rotated * Mat4d::Translation(location);
}

// 셰이더가 방향을 옮기는 행렬이다(GpuSceneLocalToWorldNoScale).
Vec3d DirectionToWorld(const Mat4d& matrix, const Vec3& direction) noexcept {
    Vec3d out(0.0, 0.0, 0.0);
    const double parts[3] = {direction.x, direction.y, direction.z};
    for (int axis = 0; axis < 3; ++axis) {
        const Vec3d row = matrix.GetScaledAxis(axis);
        out = out + row * (parts[axis] / row.Length());
    }

    return out;
}

// 셰이더는 접선을 옮기기 전에 로컬에서 법선에 직교하게 만든다(StaticMeshVertexFetch.rsh).
Vec3d TangentToWorld(const Mat4d& matrix, const RenderViewQuadVertex& vertex) noexcept {
    const Vec3 normal = vertex.normal;
    const Vec3 bitangent = Cross(normal, vertex.tangent) * vertex.bitangentSign;
    return DirectionToWorld(matrix, Cross(bitangent, normal) * vertex.bitangentSign);
}

Vec3d PositionToWorld(const Mat4d& matrix, const Vec3& position) noexcept {
    return matrix.TransformPoint(Vec3d(position));
}

// 네 모서리와 접선 기저가 모두 화면의 축과 맞는지다.
void CheckFacing(const RenderViewQuadVertex (&vertices)[RenderViewQuadVertexCount],
                 const Mat4d& object, const RenderViewQuadView& view, double halfHeight,
                 double halfWidth) noexcept {
    const Vec3d origin = object.GetTranslation();
    const Vec3d side = view.right * halfWidth;
    const Vec3d rise = view.up * halfHeight;
    CHECK(IsNear(PositionToWorld(object, vertices[TopLeft].position), origin - side + rise));
    CHECK(IsNear(PositionToWorld(object, vertices[BottomLeft].position), origin - side - rise));
    CHECK(IsNear(PositionToWorld(object, vertices[TopRight].position), origin + side + rise));
    CHECK(IsNear(PositionToWorld(object, vertices[BottomRight].position), origin + side - rise));
    const double determinant = object.Determinant() < 0.0 ? -1.0 : 1.0;
    for (const RenderViewQuadVertex& vertex : vertices) {
        const Vec3d tangent = TangentToWorld(object, vertex);
        const Vec3d normal = DirectionToWorld(object, vertex.normal);
        const double sign = static_cast<double>(vertex.bitangentSign) * determinant;
        CHECK(IsNear(tangent, view.right));
        CHECK(IsNear(normal, view.forward * -1.0));
        // 쌍법선은 V가 커지는 쪽(화면 아래)이다.
        CHECK(IsNear(Cross(normal, tangent) * sign, view.up * -1.0));
    }
}

} // namespace

// UV와 정점 순서, 가로와 세로(UE BaseSizeX는 세로다).
TEST(RenderViewQuad_CornersAndTexCoords) {
    const RenderViewQuadView view = ViewAt(Vec3d(-500.0, 0.0, 0.0), 0.0, 0.0);
    const Mat4d object = Mat4d::Identity();
    RenderViewQuadVertex vertices[RenderViewQuadVertexCount];
    REQUIRE(BuildRenderViewQuad(QuadOf(10.0f, 30.0f), view, object, vertices));
    CheckFacing(vertices, object, view, 10.0, 30.0);
    CHECK(vertices[TopLeft].texCoord == Vec2(0.0f, 0.0f));
    CHECK(vertices[BottomLeft].texCoord == Vec2(0.0f, 1.0f));
    CHECK(vertices[TopRight].texCoord == Vec2(1.0f, 0.0f));
    CHECK(vertices[BottomRight].texCoord == Vec2(1.0f, 1.0f));
    CHECK(vertices[TopLeft].opacity == 1.0f);
}

// 물체의 회전, 축마다 다른 scale, 거울상은 그림에 나타나지 않는다.
TEST(RenderViewQuad_IgnoresObjectRotationAndScale) {
    const RenderViewQuadView view = ViewAt(Vec3d(300.0, -200.0, 150.0), -25.0, 130.0);
    const Vec3d scales[] = {Vec3d(1.0, 1.0, 1.0), Vec3d(0.1, 0.1, 0.1), Vec3d(4.0, 0.25, 1.5),
                            Vec3d(-1.0, 1.0, 1.0), Vec3d(-2.0, -3.0, -0.5)};
    for (const Vec3d& scale : scales) {
        const Mat4d object =
            ObjectAt(Vec3d(-80.0, 40.0, 20.0), Rotator<double>(35.0, 70.0, -50.0), scale);
        RenderViewQuadVertex vertices[RenderViewQuadVertexCount];
        REQUIRE(BuildRenderViewQuad(QuadOf(12.0f, 48.0f), view, object, vertices));
        CheckFacing(vertices, object, view, 12.0, 48.0);
    }
}

// 회전한 자식에 축마다 다른 부모의 scale이 겹치면 행렬이 기운다. 네 점과 법선은 그래도 맞다.
TEST(RenderViewQuad_ShearedObject) {
    const RenderViewQuadView view = ViewAt(Vec3d(300.0, -200.0, 150.0), -25.0, 130.0);
    const Mat4d object =
        ObjectAt(Vec3d(0.0, 0.0, 0.0), Rotator<double>(30.0, 40.0, 0.0), Vec3d(1.0, 2.0, 1.0)) *
        Mat4d::Scale(Vec3d(3.0, 1.0, 0.5));
    RenderViewQuadVertex vertices[RenderViewQuadVertexCount];
    REQUIRE(BuildRenderViewQuad(QuadOf(10.0f, 20.0f), view, object, vertices));
    CHECK(IsNear(PositionToWorld(object, vertices[TopRight].position),
                 view.right * 20.0 + view.up * 10.0));
    CHECK(IsNear(PositionToWorld(object, vertices[BottomLeft].position),
                 view.right * -20.0 - view.up * 10.0));
    for (const RenderViewQuadVertex& vertex : vertices) {
        CHECK(IsNear(DirectionToWorld(object, vertex.normal).NormalizedOr(Vec3d(0.0, 0.0, 0.0)),
                     view.forward * -1.0));
    }
}

// 월드의 원점에서 멀어도 모서리가 정확하다.
TEST(RenderViewQuad_KeepsPrecisionFarFromOrigin) {
    const Vec3d far(4.0e9, -2.0e9, 1.0e8);
    const RenderViewQuadView view = ViewAt(far + Vec3d(-400.0, 0.0, 0.0), 0.0, 0.0);
    const Mat4d object = ObjectAt(far, Rotator<double>(0.0, 45.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    RenderViewQuadVertex vertices[RenderViewQuadVertexCount];
    REQUIRE(BuildRenderViewQuad(QuadOf(5.0f, 5.0f), view, object, vertices));
    CheckFacing(vertices, object, view, 5.0, 5.0);
}

// 앞면이 카메라를 본다: 화면에서 시계 반대 방향이다. 거울상이면 순서가 뒤집힌다.
TEST(RenderViewQuad_IndicesFaceCamera) {
    const Span<const uint16> front = RenderViewQuadIndices(false);
    const Span<const uint16> mirrored = RenderViewQuadIndices(true);
    REQUIRE(front.Size() == RenderViewQuadIndexCount);
    REQUIRE(mirrored.Size() == RenderViewQuadIndexCount);
    // 화면의 가로와 세로(위가 +)다.
    const double across[] = {-1.0, -1.0, 1.0, 1.0};
    const double rise[] = {1.0, -1.0, 1.0, -1.0};
    for (usize triangle = 0; triangle < 2; ++triangle) {
        const auto area = [&](Span<const uint16> indices) noexcept {
            const uint16 a = indices[triangle * 3];
            const uint16 b = indices[triangle * 3 + 1];
            const uint16 c = indices[triangle * 3 + 2];
            return (across[b] - across[a]) * (rise[c] - rise[a]) -
                   (across[c] - across[a]) * (rise[b] - rise[a]);
        };
        CHECK(area(front) > 0.0);
        CHECK(area(mirrored) < 0.0);
    }
}

// 화면 기준 크기는 거리에 비례해 커져 화면에서 같다. 가로에만 투영의 비율을 곱한다. 직교면 cm다.
TEST(RenderViewQuad_ScreenSpaceSize) {
    RenderViewQuad quad = QuadOf(0.1f, 0.1f);
    quad.sizeIsInScreenSpace = true;
    const Mat4d object = Mat4d::Identity();
    RenderViewQuadVertex vertices[RenderViewQuadVertexCount];
    for (const double depth : {100.0, 2000.0}) {
        // 옆으로 비켜 있어도 거리가 아니라 깊이(clip w)를 쓴다.
        RenderViewQuadView view = ViewAt(Vec3d(-depth, 75.0, 0.0), 0.0, 0.0);
        view.widthScale = 0.5625;
        REQUIRE(BuildRenderViewQuad(quad, view, object, vertices));
        CheckFacing(vertices, object, view, 0.1 * depth, 0.1 * depth * 0.5625);
        view.orthographic = true;
        REQUIRE(BuildRenderViewQuad(quad, view, object, vertices));
        CheckFacing(vertices, object, view, 0.1, 0.1 * 0.5625);
    }
}

// 커브는 카메라와의 거리로 크기와 알파를 바꾼다. 알파는 [0, 1]로 자른다. 키가 없는 커브는 기본값,
// 그것도 없으면 0이다.
TEST(RenderViewQuad_DistanceCurves) {
    TangentCurveKey size[2];
    size[0].value = 1.0f;
    size[1].time = 1000.0f;
    size[1].value = 3.0f;
    TangentCurveKey opacity[2];
    opacity[0].value = 2.0f;
    opacity[1].time = 1000.0f;
    opacity[1].value = -1.0f;
    RenderViewQuad quad = QuadOf(10.0f, 20.0f);
    quad.sizeCurve.keys = Span<const TangentCurveKey>(size, 2);
    quad.sizeCurve.present = true;
    quad.opacityCurve.keys = Span<const TangentCurveKey>(opacity, 2);
    quad.opacityCurve.present = true;
    const Mat4d object = Mat4d::Identity();
    RenderViewQuadVertex vertices[RenderViewQuadVertexCount];
    // 거리 500: 크기 2배, 알파 0.5.
    RenderViewQuadView view = ViewAt(Vec3d(-300.0, 400.0, 0.0), 0.0, 0.0);
    REQUIRE(BuildRenderViewQuad(quad, view, object, vertices));
    CheckFacing(vertices, object, view, 20.0, 40.0);
    CHECK(math::Abs(vertices[TopLeft].opacity - 0.5f) < 1.0e-4f);
    view = ViewAt(Vec3d(0.0, 0.0, 0.0), 0.0, 0.0);
    REQUIRE(BuildRenderViewQuad(quad, view, object, vertices));
    CHECK(vertices[BottomRight].opacity == 1.0f);
    view = ViewAt(Vec3d(-5000.0, 0.0, 0.0), 0.0, 0.0);
    REQUIRE(BuildRenderViewQuad(quad, view, object, vertices));
    CHECK(vertices[BottomRight].opacity == 0.0f);
    CheckFacing(vertices, object, view, 30.0, 60.0);

    quad.opacityCurve.keys = {};
    REQUIRE(BuildRenderViewQuad(quad, view, object, vertices));
    CHECK(vertices[TopLeft].opacity == 0.0f);
    quad.opacityCurve.defaultValue = Optional<float>(0.25f);
    REQUIRE(BuildRenderViewQuad(quad, view, object, vertices));
    CHECK(vertices[TopLeft].opacity == 0.25f);
}

// 뒤집을 수 없는 행렬과 유한하지 않은 결과는 만들지 않는다.
TEST(RenderViewQuad_RejectsWhatCannotBeDrawn) {
    const RenderViewQuadView view = ViewAt(Vec3d(-500.0, 0.0, 0.0), 0.0, 0.0);
    RenderViewQuadVertex vertices[RenderViewQuadVertexCount];
    CHECK(!BuildRenderViewQuad(QuadOf(1.0f, 1.0f), view, Mat4d::Scale(Vec3d(0.0, 0.0, 0.0)),
                               vertices));
    CHECK(!BuildRenderViewQuad(QuadOf(1.0f, 1.0f), view, Mat4d::Scale(Vec3d(1.0, 0.0, 1.0)),
                               vertices));
    CHECK(!BuildRenderViewQuad(QuadOf(NAN, 1.0f), view, Mat4d::Identity(), vertices));
    TangentCurveKey broken;
    broken.value = NAN;
    RenderViewQuad quad = QuadOf(1.0f, 1.0f);
    quad.opacityCurve.keys = Span<const TangentCurveKey>(&broken, 1);
    quad.opacityCurve.present = true;
    CHECK(!BuildRenderViewQuad(quad, view, Mat4d::Identity(), vertices));
}

} // namespace render_view_quad_tests_file
