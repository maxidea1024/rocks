#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/VectorUtility.h>
#include <Renderer/SplineMeshReference.h>
#include <Renderer/SplineMeshValues.h>
#include <Shared/SplineMeshLayout.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>
#include <WorldIntegration/Components/SplineMeshRenderDesc.h>
#include <math.h>
#include <stdio.h>

// 정점 셰이더의 휘는 식과 SplineMeshCurve의 대조다(Docs/Design/Renderer 56.11절 시험 6). 아래의
// Shader* 함수는 Engine/Shaders/Private/VertexInput/SplineMeshFormula.rsh를 줄마다 옮긴 것이다. 그
// 파일을 고치면 여기도 고친다. 실제 셰이더는 Sandbox 장면 SM이 본다.
using namespace rocks;

namespace spline_mesh_shader_formula_tests_file {

namespace {

constexpr double MeshLength = 100.0;
constexpr int32 RandomCurves = 400;
constexpr int32 PointsPerCurve = 20;
// 장면의 값은 float다. 수백 cm 곡선의 자리에서 남는 오차의 한도다(cm).
constexpr double PositionTolerance = 0.05;
constexpr double DirectionTolerance = 1.0e-3;
constexpr float MinSquaredLength = 1.0e-8f;

struct ShaderSlice {
    Vec3 origin;
    Vec3 axes[3];
    Vec3 scale;
};

float ShaderAxisValue(const Vec3& value, uint32 axis) noexcept {
    return axis == 0u ? value.x : (axis == 1u ? value.y : value.z);
}

Vec3 ShaderSafeNormal(const Vec3& value) noexcept {
    const float squared = Dot(value, value);
    return squared < MinSquaredLength ? Vec3(0.0f, 0.0f, 0.0f) : value * (1.0f / sqrtf(squared));
}

float ShaderSign(float value) noexcept {
    return value < 0.0f ? -1.0f : 1.0f;
}

float ShaderClamp(float value, float low, float high) noexcept {
    return fminf(fmaxf(value, low), high);
}

float ShaderLerp(float from, float to, float blend) noexcept {
    return from + (to - from) * blend;
}

Vec2 ShaderLerp(const Vec2& from, const Vec2& to, float blend) noexcept {
    return Vec2(ShaderLerp(from.x, to.x, blend), ShaderLerp(from.y, to.y, blend));
}

float ShaderRatio(const render::RenderSplineMeshDesc& spline, float distance) noexcept {
    return spline.meshRange == 0.0f ? 0.0f : (distance - spline.meshLow) / spline.meshRange;
}

float ShaderBlend(const render::RenderSplineMeshDesc& spline, float ratio) noexcept {
    const float unit = ShaderClamp(ratio, 0.0f, 1.0f);
    return spline.smoothInterpolation ? unit * unit * (3.0f - 2.0f * unit) : ratio;
}

Vec2 ShaderScaleAt(const render::RenderSplineMeshDesc& spline, float ratio) noexcept {
    return ShaderLerp(spline.startScale, spline.endScale, ShaderBlend(spline, ratio));
}

ShaderSlice ShaderSliceAt(const render::RenderSplineMeshDesc& spline, float ratio) noexcept {
    const Vec3 p0 = spline.startPosition;
    const Vec3 p1 = spline.endPosition;
    const Vec3 t0 = spline.startTangent;
    const Vec3 t1 = spline.endTangent;
    const float inside = ShaderClamp(ratio, spline.minRatio, spline.maxRatio);
    const Vec3 a = (p0 - p1) * 6.0f + (t0 + t1) * 3.0f;
    const Vec3 b = (p1 - p0) * 6.0f - t0 * 4.0f - t1 * 2.0f;
    const Vec3 tangent = (a * inside + b) * inside + t0;
    const float square = inside * inside;
    const float cube = square * inside;
    const Vec3 position = p0 * (2.0f * cube - 3.0f * square + 1.0f) +
                          t0 * (cube - 2.0f * square + inside) + t1 * (cube - square) +
                          p1 * (3.0f * square - 2.0f * cube) + tangent * (ratio - inside);
    const Vec3 forward = ShaderSafeNormal(tangent);
    const Vec3 baseRight = ShaderSafeNormal(Cross(spline.upDirection, forward));
    const Vec3 baseUp = ShaderSafeNormal(Cross(forward, baseRight));
    const float blend = ShaderBlend(spline, ratio);
    const Vec2 offset = ShaderLerp(spline.startOffset, spline.endOffset, blend);
    const float roll = ShaderLerp(spline.startRoll, spline.endRoll, blend);
    const Vec3 right = baseRight * cosf(roll) - baseUp * sinf(roll);
    const Vec3 up = baseUp * cosf(roll) + baseRight * sinf(roll);
    const Vec2 scale = ShaderScaleAt(spline, ratio);
    const auto axis = static_cast<uint32>(spline.forwardAxis);
    const Vec3 along = position + baseRight * offset.x + baseUp * offset.y;
    if (axis == 0u) {
        return ShaderSlice{along, {forward, right, up}, Vec3(1.0f, scale.x, scale.y)};
    }

    if (axis == 1u) {
        return ShaderSlice{along, {up, forward, right}, Vec3(scale.y, 1.0f, scale.x)};
    }

    return ShaderSlice{along, {right, up, forward}, Vec3(scale.x, scale.y, 1.0f)};
}

Vec3 ShaderDeformPoint(const render::RenderSplineMeshDesc& spline, const Vec3& point) noexcept {
    const auto axis = static_cast<uint32>(spline.forwardAxis);
    const ShaderSlice slice =
        ShaderSliceAt(spline, ShaderRatio(spline, ShaderAxisValue(point, axis)));
    const Vec3 inSlice(axis == 0u ? 0.0f : point.x, axis == 1u ? 0.0f : point.y,
                       axis == 2u ? 0.0f : point.z);
    return slice.origin + slice.axes[0] * (inSlice.x * slice.scale.x) +
           slice.axes[1] * (inSlice.y * slice.scale.y) +
           slice.axes[2] * (inSlice.z * slice.scale.z);
}

Vec3 ShaderDeformDirection(const render::RenderSplineMeshDesc& spline, const ShaderSlice& slice,
                           const Vec3& direction) noexcept {
    const auto axis = static_cast<uint32>(spline.forwardAxis);
    const float forwardSign = ShaderSign(spline.meshRange);
    const Vec3 bent =
        slice.axes[0] * (direction.x * (axis == 0u ? forwardSign : ShaderSign(slice.scale.x))) +
        slice.axes[1] * (direction.y * (axis == 1u ? forwardSign : ShaderSign(slice.scale.y))) +
        slice.axes[2] * (direction.z * (axis == 2u ? forwardSign : ShaderSign(slice.scale.z)));
    return Dot(bent, bent) < MinSquaredLength ? direction : bent;
}

float ShaderMirrorSign(const render::RenderSplineMeshDesc& spline, float ratio) noexcept {
    const Vec2 scale = ShaderScaleAt(spline, ratio);
    return ShaderSign(scale.x) * ShaderSign(scale.y) * ShaderSign(spline.meshRange);
}

double Between(RandomStream& random, double low, double high) noexcept {
    return low + (high - low) * random.NextDouble01();
}

Vec3d RandomVector(RandomStream& random, double reach) noexcept {
    const double x = Between(random, -reach, reach);
    const double y = Between(random, -reach, reach);
    return Vec3d(x, y, Between(random, -reach, reach));
}

Vec2d RandomPair(RandomStream& random, double reach) noexcept {
    const double x = Between(random, -reach, reach);
    return Vec2d(x, Between(random, -reach, reach));
}

SplineMeshParams RandomParams(RandomStream& random) noexcept {
    constexpr double Reach = 500.0;
    SplineMeshParams params;
    params.startPos = RandomVector(random, Reach);
    params.startTangent = RandomVector(random, Reach);
    params.endPos = RandomVector(random, Reach);
    params.endTangent = RandomVector(random, Reach);
    params.startScale = RandomPair(random, 2.0);
    params.endScale = RandomPair(random, 2.0);
    params.startOffset = RandomPair(random, 50.0);
    params.endOffset = RandomPair(random, 50.0);
    params.startRoll = Between(random, -math::Pi<double>, math::Pi<double>);
    params.endRoll = Between(random, -math::Pi<double>, math::Pi<double>);
    return params;
}

ComponentBounds CubeAlong(SplineMeshAxis axis) noexcept {
    ComponentBounds bounds;
    bounds.origin = Vec3d(axis == SplineMeshAxis::X ? MeshLength * 0.5 : 0.0,
                          axis == SplineMeshAxis::Y ? MeshLength * 0.5 : 0.0,
                          axis == SplineMeshAxis::Z ? MeshLength * 0.5 : 0.0);
    bounds.boxExtent = Vec3d::Splat(MeshLength * 0.5);
    bounds.sphereRadius = bounds.boxExtent.Length();
    return bounds;
}

Vec3 ToFloat(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

bool SameVector(const Vec3& value, const Vec3d& expected, double tolerance) noexcept {
    const Vec3d wide(value.x, value.y, value.z);
    const bool same = (wide - expected).MaxAbsComponent() <= tolerance;
    if (!same) {
        printf("  (%.6f, %.6f, %.6f), expected (%.6f, %.6f, %.6f)\n", wide.x, wide.y, wide.z,
               expected.x, expected.y, expected.z);
    }

    return same;
}

} // namespace

// 축, smoothstep, 경계 값(뒤집힌 것 포함), 상자 밖의 점까지 점과 방향, 거울상이 같다.
TEST(SplineMesh_ShaderFormulaMatchesTheCurve) {
    RandomStream random(560);
    for (int32 index = 0; index < RandomCurves; ++index) {
        const SplineMeshParams params = RandomParams(random);
        const auto axis = static_cast<SplineMeshAxis>(index % 3);
        const bool smooth = index % 2 == 0;
        double low = 0.0;
        double high = 0.0;
        if (index % 4 >= 2) {
            low = Between(random, -20.0, 40.0);
            high = Between(random, 60.0, 120.0);
        }

        if (index % 8 >= 6) {
            const double kept = low;
            low = high;
            high = kept;
        }

        const Vec3d up = RandomVector(random, 1.0).TryNormalize().Value();
        const ComponentBounds bounds = CubeAlong(axis);
        const SplineMeshCurve curve(params, up, axis, smooth, low, high, bounds, bounds);
        const render::RenderSplineMeshDesc spline = SplineMeshRenderDesc(curve);
        shader::ShaderFloat4 rows[render::SplineMeshFloat4Count];
        render::PackSplineMesh(spline, rows);
        // Polyte 시험이 쓰는 기준도 같은 식이다.
        const render::SplineMeshReference reference(rows);
        CHECK(reference.IsMirrored() == render::IsSplineMeshStartMirrored(spline));
        for (int32 sample = 0; sample < PointsPerCurve; ++sample) {
            const Vec3d point(Between(random, -50.0, 150.0), Between(random, -50.0, 150.0),
                              Between(random, -50.0, 150.0));
            REQUIRE(SameVector(ShaderDeformPoint(spline, ToFloat(point)), curve.DeformPoint(point),
                               PositionTolerance));
            REQUIRE((reference.DeformPoint(point) - curve.DeformPoint(point)).MaxAbsComponent() <=
                    PositionTolerance);

            const double distance = point[static_cast<usize>(axis)];
            const float ratio = ShaderRatio(spline, static_cast<float>(distance));
            const Vec3d direction = RandomVector(random, 1.0).TryNormalize().Value();
            REQUIRE(SameVector(
                ShaderDeformDirection(spline, ShaderSliceAt(spline, ratio), ToFloat(direction)),
                curve.DeformDirection(distance, direction), DirectionTolerance));
            CHECK((ShaderMirrorSign(spline, ratio) < 0.0f) == curve.IsMirroredAt(distance));
        }
    }
}

// 두께가 없는 메시와 한 점으로 준 곡선도 유한하다. 돌릴 방향이 없으면 셰이더는 원래 방향을 쓴다.
TEST(SplineMesh_ShaderFormulaKeepsDegenerateCurvesFinite) {
    ComponentBounds flat = CubeAlong(SplineMeshAxis::X);
    flat.boxExtent.x = 0.0;
    const SplineMeshParams straight;
    const SplineMeshCurve thin(straight, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0, 0.0, flat,
                               flat);
    const render::RenderSplineMeshDesc thinDesc = SplineMeshRenderDesc(thin);
    CHECK(thinDesc.meshRange == 0.0f);
    const Vec3d point(50.0, 10.0, 20.0);
    CHECK(SameVector(ShaderDeformPoint(thinDesc, ToFloat(point)), thin.DeformPoint(point),
                     PositionTolerance));

    SplineMeshParams collapsed;
    collapsed.startPos = collapsed.endPos = Vec3d(7.0, 8.0, 9.0);
    collapsed.startTangent = collapsed.endTangent = Vec3d::Zero();
    const ComponentBounds cube = CubeAlong(SplineMeshAxis::X);
    const SplineMeshCurve dot(collapsed, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0, 0.0, cube,
                              cube);
    const render::RenderSplineMeshDesc dotDesc = SplineMeshRenderDesc(dot);
    CHECK(SameVector(ShaderDeformPoint(dotDesc, ToFloat(point)), Vec3d(7.0, 8.0, 9.0),
                     PositionTolerance));
    CHECK(dot.DeformDirection(50.0, Vec3d::UnitY()) == Vec3d::Zero());
    CHECK(ShaderDeformDirection(dotDesc, ShaderSliceAt(dotDesc, 0.5f), Vec3(0.0f, 1.0f, 0.0f)) ==
          Vec3(0.0f, 1.0f, 0.0f));
}

// 렌더러로 가는 상자는 곡선이 감싸는 상자다.
TEST(SplineMesh_RenderBoundsAreTheBentBox) {
    RandomStream random(561);
    const ComponentBounds cube = CubeAlong(SplineMeshAxis::Y);
    const SplineMeshCurve curve(RandomParams(random), Vec3d::UnitZ(), SplineMeshAxis::Y, true, 0.0,
                                0.0, cube, cube);
    const ComponentBounds bent = curve.DeformBounds();
    const render::RenderLocalBounds sent = SplineMeshRenderBounds(curve);
    CHECK(sent.center == bent.origin && sent.extent == bent.boxExtent);
    CHECK(sent.sphereRadius == bent.sphereRadius);
}

} // namespace spline_mesh_shader_formula_tests_file
