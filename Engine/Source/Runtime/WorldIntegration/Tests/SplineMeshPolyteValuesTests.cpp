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
#include <WorldIntegration/Components/SplineMeshPolyteValues.h>
#include <WorldIntegration/Components/SplineMeshRenderDesc.h>
#include <math.h>
#include <stdio.h>

// 휘는 Polyte 메시의 culling 값이 정말 상한인지 본다(Docs/Design/Renderer 56.10.1절, 56.11절 시험
// 10): 두 점 사이의 거리와, 표본 사이로 부푸는 양이다.
using namespace rocks;

namespace spline_mesh_polyte_values_tests_file {

namespace {

constexpr double MeshLength = 100.0;
constexpr int32 RandomCurves = 300;
constexpr int32 SamplesPerCurve = 400;
constexpr int32 BoxesPerCurve = 20;
constexpr float ScaleLimit = 1.0e6f;
constexpr float BulgeLimit = 1.0e12f;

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

ComponentBounds TestBox() noexcept {
    ComponentBounds box;
    box.origin = Vec3d(20.0, -5.0, 10.0);
    box.boxExtent = Vec3d(MeshLength * 0.5, MeshLength * 0.3, MeshLength * 0.4);
    box.sphereRadius = box.boxExtent.Length();
    return box;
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

Vec3d PointIn(RandomStream& random, const ComponentBounds& box) noexcept {
    const Vec3d unit = RandomVector(random, 1.0);
    return box.origin + unit * box.boxExtent;
}

Vec3d ClampTo(const Vec3d& point, const ComponentBounds& box) noexcept {
    return ComponentMin(ComponentMax(point, box.origin - box.boxExtent),
                        box.origin + box.boxExtent);
}

render::RenderSplineMeshDesc MeasuredDesc(const SplineMeshCurve& curve,
                                          const ComponentBounds& box) noexcept {
    render::RenderSplineMeshDesc desc = SplineMeshRenderDesc(curve);
    CHECK(desc.polyteMaxStretch == 1.0f && desc.polyteErrorScale == 1.0f);
    CHECK(desc.polyteBulge == 0.0f);
    SetSplineMeshPolyteValues(curve, box, desc);
    return desc;
}

// 두 점 사이의 거리가 polyteMaxStretch배보다 늘어나지 않는가다.
bool HoldsStretch(RandomStream& random, const SplineMeshCurve& curve, const ComponentBounds& box,
                  float stretch) noexcept {
    const Vec3d from = PointIn(random, box);
    const double reach = pow(10.0, Between(random, -3.0, 2.0));
    const Vec3d to = ClampTo(from + RandomVector(random, reach), box);
    const double before = (to - from).Length();
    const double after = (curve.DeformPoint(to) - curve.DeformPoint(from)).Length();
    // 휜 자리의 계산 잔차다.
    constexpr double Residue = 1.0e-9;
    const bool holds = after <= before * static_cast<double>(stretch) + Residue;
    if (!holds) {
        printf("  %.9f cm became %.9f cm, the limit is %.4f times\n", before, after,
               static_cast<double>(stretch));
    }

    return holds;
}

// 단면 안의 같은 자리를 지나는 선에서, 두 표본을 감싼 상자를 여유만큼 넓히면 사이의 점이 드는가다.
bool HoldsPadding(RandomStream& random, const SplineMeshCurve& curve, const ComponentBounds& box,
                  const render::RenderSplineMeshDesc& desc) noexcept {
    const auto axis = static_cast<usize>(curve.ForwardAxis());
    const Vec3d units[3] = {Vec3d::UnitX(), Vec3d::UnitY(), Vec3d::UnitZ()};
    const Vec3d first = PointIn(random, box);
    const double wanted = pow(10.0, Between(random, -2.0, 1.2));
    const Vec3d last = ClampTo(first + units[axis] * wanted, box);
    const double length = last[axis] - first[axis];
    const Vec3d middle = first + units[axis] * (length * random.NextDouble01());
    const double range = math::Abs(curve.MeshRange());
    const double step = range == 0.0 ? 0.0 : length / range;
    const double stretch = static_cast<double>(desc.polyteMaxStretch);
    const double pad = math::Min(static_cast<double>(desc.polyteBulge) * step * step / 8.0 +
                                     stretch * length / 32.0,
                                 stretch * length * 0.5);
    const Vec3d start = curve.DeformPoint(first);
    const Vec3d end = curve.DeformPoint(last);
    const Vec3d bent = curve.DeformPoint(middle);
    const Vec3d outside =
        ComponentMax(ComponentMin(start, end) - bent, bent - ComponentMax(start, end));
    constexpr double Residue = 1.0e-9;
    const bool holds = outside.MaxComponent() <= pad + Residue;
    if (!holds) {
        printf("  %.9f cm outside, the padding is %.9f cm\n", outside.MaxComponent(), pad);
    }

    return holds;
}

// 휜 상자가 상자 안의 점을 모두 감싸는가다. box는 메시 상자 안의 cluster 상자다.
bool HoldsBentBox(RandomStream& random, const SplineMeshCurve& curve, const ComponentBounds& box,
                  const render::RenderSplineMeshDesc& desc) noexcept {
    shader::ShaderFloat4 rows[render::SplineMeshFloat4Count];
    render::PackSplineMesh(desc, rows);
    Vec3d center = box.origin;
    Vec3d extent = box.boxExtent;
    render::SplineMeshReference(rows).BendBox(center, extent);
    // 기준은 float로 올린 값을 읽는다.
    constexpr double Residue = 0.01;
    for (int32 sample = 0; sample < 20; ++sample) {
        const Vec3d offset = curve.DeformPoint(PointIn(random, box)) - center;
        const Vec3d outside = ComponentMax(offset, offset * -1.0) - extent;
        if (outside.MaxComponent() > Residue) {
            printf("  %.6f cm outside the bent box\n", outside.MaxComponent());
            return false;
        }
    }

    return true;
}

} // namespace

// 휘지 않고 늘이지 않은 곡선은 표본의 몫만 남는다.
TEST(SplineMesh_PolyteValuesOfAStraightMesh) {
    const ComponentBounds box = TestBox();
    SplineMeshParams params;
    params.endPos = params.startTangent = params.endTangent = Vec3d(MeshLength, 0.0, 0.0);
    const SplineMeshCurve same(params, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0, 0.0, box,
                               box);
    const render::RenderSplineMeshDesc plain = MeasuredDesc(same, box);
    CHECK(plain.polyteMaxStretch >= 1.0f && plain.polyteMaxStretch < 1.07f);
    CHECK(math::Abs(plain.polyteErrorScale - 1.0f) < 1.0e-5f);
    CHECK(plain.polyteBulge < 1.0e-3f);

    // 세 배 길이로 늘이고 단면을 반으로 줄인다. 오차는 가장 작은 배율을 따른다.
    params.endPos = params.startTangent = params.endTangent = Vec3d(3.0 * MeshLength, 0.0, 0.0);
    params.startScale = params.endScale = Vec2d(-0.5, 1.5);
    const SplineMeshCurve longer(params, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0, 0.0, box,
                                 box);
    const render::RenderSplineMeshDesc stretched = MeasuredDesc(longer, box);
    CHECK(stretched.polyteMaxStretch >= 3.0f && stretched.polyteMaxStretch < 3.2f);
    CHECK(math::Abs(stretched.polyteErrorScale - 0.5f) < 1.0e-5f);

    // 짧게 줄이면 진행 축의 배율이 가장 작다.
    params.endPos = params.startTangent = params.endTangent = Vec3d(0.25 * MeshLength, 0.0, 0.0);
    params.startScale = params.endScale = Vec2d::One();
    const SplineMeshCurve shorter(params, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0, 0.0, box,
                                  box);
    CHECK(math::Abs(MeasuredDesc(shorter, box).polyteErrorScale - 0.25f) < 1.0e-5f);

    // 비틀면 바깥쪽이 지나는 길이만큼 는다.
    params.endRoll = 1.0;
    const SplineMeshCurve twisted(params, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0, 0.0, box,
                                  box);
    const double radius = Vec2d(box.boxExtent.y, box.boxExtent.z).Length();
    const auto expected = static_cast<float>(0.25 + radius / MeshLength);
    CHECK(math::Abs(MeasuredDesc(twisted, box).polyteErrorScale - expected) < 1.0e-5f);
}

// 축, smoothstep, 경계 값(뒤집힌 것 포함)과 단면의 방향이 튀는 곡선까지 상한이 지켜진다.
TEST(SplineMesh_PolyteValuesAreLimits) {
    RandomStream random(5610);
    const ComponentBounds box = TestBox();
    for (int32 index = 0; index < RandomCurves; ++index) {
        double low = 0.0;
        double high = 0.0;
        if (index % 4 >= 2) {
            low = Between(random, -60.0, 0.0);
            high = Between(random, 30.0, 90.0);
        }

        if (index % 8 >= 6) {
            const double kept = low;
            low = high;
            high = kept;
        }

        const Vec3d up = RandomVector(random, 1.0).TryNormalize().Value();
        const auto axis = static_cast<SplineMeshAxis>(index % 3);
        const SplineMeshCurve curve(RandomParams(random), up, axis, index % 2 == 0, low, high, box,
                                    box);
        const render::RenderSplineMeshDesc desc = MeasuredDesc(curve, box);
        REQUIRE(desc.polyteMaxStretch > 0.0f && desc.polyteErrorScale >= 0.0f);
        REQUIRE(desc.polyteBulge >= 0.0f);
        if (desc.polyteMaxStretch >= ScaleLimit) {
            // 한계에서 멈춘 값은 상한이 아니다.
            continue;
        }

        for (int32 sample = 0; sample < SamplesPerCurve; ++sample) {
            REQUIRE(HoldsStretch(random, curve, box, desc.polyteMaxStretch));
            REQUIRE(HoldsPadding(random, curve, box, desc));
        }

        for (int32 cluster = 0; cluster < BoxesPerCurve; ++cluster) {
            const Vec3d a = PointIn(random, box);
            const Vec3d b = PointIn(random, box);
            ComponentBounds inside;
            inside.origin = (a + b) * 0.5;
            inside.boxExtent = ComponentMax(a, b) - inside.origin;
            REQUIRE(HoldsBentBox(random, curve, inside, desc));
        }

        REQUIRE(HoldsBentBox(random, curve, box, desc));
    }
}

// 두께가 없는 메시, 한 점으로 준 곡선, 아주 큰 곡선도 유한하다.
TEST(SplineMesh_PolyteValuesStayFinite) {
    ComponentBounds flat = TestBox();
    flat.boxExtent.x = 0.0;
    const SplineMeshCurve thin(SplineMeshParams{}, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0,
                               0.0, flat, flat);
    const render::RenderSplineMeshDesc thinDesc = MeasuredDesc(thin, flat);
    CHECK(thinDesc.polyteMaxStretch >= 1.0f && thinDesc.polyteMaxStretch < 1.07f);
    CHECK(thinDesc.polyteErrorScale == 1.0f && thinDesc.polyteBulge == 0.0f);

    const ComponentBounds box = TestBox();
    SplineMeshParams collapsed;
    collapsed.startPos = collapsed.endPos = Vec3d(7.0, 8.0, 9.0);
    collapsed.startTangent = collapsed.endTangent = Vec3d::Zero();
    const SplineMeshCurve dot(collapsed, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0, 0.0, box,
                              box);
    const render::RenderSplineMeshDesc dotDesc = MeasuredDesc(dot, box);
    CHECK(dotDesc.polyteMaxStretch == 0.0f && dotDesc.polyteErrorScale == 0.0f);
    CHECK(dotDesc.polyteBulge == 0.0f);

    SplineMeshParams huge;
    huge.endPos = Vec3d(1.0e30, 0.0, 0.0);
    huge.startTangent = Vec3d(0.0, 1.0e30, 0.0);
    huge.endTangent = Vec3d(0.0, 0.0, 1.0e30);
    const SplineMeshCurve distant(huge, Vec3d::UnitZ(), SplineMeshAxis::X, true, 0.0, 0.0, box,
                                  box);
    const render::RenderSplineMeshDesc farDesc = MeasuredDesc(distant, box);
    CHECK(farDesc.polyteMaxStretch == ScaleLimit && farDesc.polyteBulge == BulgeLimit);
    CHECK(farDesc.polyteErrorScale == 1.0f);
}

} // namespace spline_mesh_polyte_values_tests_file
