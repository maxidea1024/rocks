// quad로 묶은 표면 점의 시험이다(Docs/Design/Ignis 14.9.12절 "표본점과 mip" — CPU 단독): 이웃 칸을
// 삼각형 평면에 내리는 자리, 공급이 받는 묶음의 검사, 격자와 같은 미분.
#include "../Private/Material/PlaceBakePointQuad.h"
#include "BakeMaterialEvalFixture.h"
#include "BakeMaterialSupplyFixture.h"

#include <Core/Math/MathUtility.h>

using namespace rocks;
namespace bake_point_quad_tests_file {

using namespace rocks::bake_material;
using namespace rocks::bake_material_test;
using namespace rocks::material;

namespace {

constexpr float Tolerance = 1.0e-6f;
constexpr uint32 TestQuad = 5;
constexpr uint32 LastTexel = BakeMaterialQuadTexels - 1;

struct PointQuadFixture : SupplyFixture {
    // 한 quad를 만들고 그 네 칸을 본다.
    void Place(const BakePointQuadHit& hit) noexcept {
        PlaceBakePointQuad(mesh, instance, hit, TestQuad, points, barycentrics);
    }

    const BakeSupplyPoint& Point(uint32 texel) const noexcept {
        return points[BakeMaterialQuadLane(TestQuad, texel)];
    }

    bool HasWeights(uint32 texel, float b1, float b2) const noexcept {
        const uint32 first = BakeMaterialQuadLane(TestQuad, texel) * BakeMaterialBarycentrics;
        return math::Abs(barycentrics[first] - b1) <= Tolerance &&
               math::Abs(barycentrics[first + 1] - b2) <= Tolerance;
    }

    BakeSupplyPoint points[BakeMaterialLanes];
};

// 첫 삼각형의 world 변은 (0, 20, 0)과 (−30, 20, 0)이다. stepY에는 평면에 수직인 성분이 있다.
BakePointQuadHit TestHit() noexcept {
    BakePointQuadHit hit;
    hit.isFront = false;
    hit.barycentric = Vec2d(0.5, 0.2);
    hit.texel = LastTexel;
    hit.stepX = Vec3d(0.0, 2.0, 0.0);
    hit.stepY = Vec3d(-3.0, 0.0, 5.0);
    hit.position = Vec2d(11.0, 21.0);
    return hit;
}

} // namespace

// 맞은 점은 그 칸에 그대로 있고, 나머지 칸은 평면에 수직으로 내린 자리다.
TEST(BakePointQuad_ProjectsNeighborsOntoTriangle) {
    PointQuadFixture f;
    f.Place(TestHit());
    CHECK(f.HasWeights(3, 0.5f, 0.2f));
    // 왼쪽은 b1 −0.1이다. 위쪽은 x +3이므로 b1 +0.1, b2 −0.1이다.
    CHECK(f.HasWeights(2, 0.4f, 0.2f));
    CHECK(f.HasWeights(1, 0.6f, 0.1f));
    CHECK(f.HasWeights(0, 0.5f, 0.1f));
    for (uint32 texel = 0; texel < BakeMaterialQuadTexels; ++texel) {
        const BakeSupplyPoint& point = f.Point(texel);
        CHECK(point.triangle == 0 && !point.isFront);
        CHECK(point.position.x == 10.0 + texel % BakeMaterialQuadLanes);
        CHECK(point.position.y == 20.0 + texel / BakeMaterialQuadLanes);
    }
}

// 넓이가 없는 삼각형은 네 칸이 같은 자리다.
TEST(BakePointQuad_DegenerateTriangleKeepsOnePoint) {
    PointQuadFixture f;
    // 한 줄에 놓인 꼭짓점 셋과 한 점에 모인 꼭짓점 셋이다.
    const Vec3 corners[] = {Vec3(20.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)};
    for (const Vec3& corner : corners) {
        f.positions[2] = corner;
        f.positions[1] = corner * 0.5f;
        f.Place(TestHit());
        for (uint32 texel = 0; texel < BakeMaterialQuadTexels; ++texel) {
            CHECK(f.HasWeights(texel, 0.5f, 0.2f));
        }
    }
}

// quad의 네 칸은 한 삼각형의 한쪽 면이고, 칸은 늘 64개다.
TEST(BakePointQuad_SupplyChecksPlace) {
    PointQuadFixture f;
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        f.points[lane].triangle = lane / BakeMaterialQuadLanes % BakeMaterialQuadLanes;
    }

    BakeMaterialSupply supply = f.InstanceSupply();
    const auto set = [&f, &supply](usize count) noexcept {
        BakeSupplyPlace place;
        place.pointQuads = Span<const BakeSupplyPoint>(f.points, count);
        return supply.SetPlace(place);
    };
    const auto isRejected = [&set](usize count) noexcept {
        const auto result = set(count);
        return !result && result.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(set(BakeMaterialLanes).IsOk());
    CHECK(isRejected(BakeMaterialLanes - 1));

    const uint32 last = BakeMaterialQuadLane(TestQuad, LastTexel);
    const BakeSupplyPoint kept = f.points[last];
    f.points[last].isFront = !kept.isFront;
    CHECK(isRejected(BakeMaterialLanes));
    f.points[last] = kept;
    f.points[last].triangle = 1 - kept.triangle;
    CHECK(isRejected(BakeMaterialLanes));
    for (uint32 texel = 0; texel < BakeMaterialQuadTexels; ++texel) {
        // 없는 삼각형이다.
        f.points[BakeMaterialQuadLane(TestQuad, texel)].triangle = 2;
    }

    CHECK(isRejected(BakeMaterialLanes));
}

// 같은 무게중심이면 격자 묶음과 값과 미분이 같다.
TEST(BakePointQuad_DerivativesMatchGrid) {
    EvalFixture f;
    const IrValueId uv = f.TexCoord(f.UInt(0));
    const IrValueId values[] = {f.Unary(IrOp::Ddx, uv), f.Unary(IrOp::Ddy, uv), uv};
    REQUIRE(f.Build(values));
    uint32 corners[CornerSlots * 2];
    const float uvs[] = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f};
    FillFloats(corners, uvs);
    f.inputs.Set("TexCoord", corners, 2, 1, true);
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        f.barycentrics[lane * 2] = static_cast<float>(lane % BakeMaterialGridSide) / 16.0f;
        f.barycentrics[lane * 2 + 1] = static_cast<float>(lane / BakeMaterialGridSide) / 32.0f;
    }

    constexpr uint32 Outputs = 3;
    constexpr uint32 Components = 2;
    float expected[Outputs][BakeMaterialLanes][Components];
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());
    for (uint32 output = 0; output < Outputs; ++output) {
        for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
            for (uint32 component = 0; component < Components; ++component) {
                expected[output][lane][component] = f.Value(output, lane, component);
            }
        }
    }

    // 미분이 0이면 견줄 것이 없다.
    CHECK(expected[0][0][0] == 1.0f / 16.0f);
    REQUIRE(f.Run(BakeMaterialLanes, BakeMaterialBatchKind::PointQuad).IsOk());
    for (uint32 output = 0; output < Outputs; ++output) {
        for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
            for (uint32 component = 0; component < Components; ++component) {
                CHECK(Same(f.Value(output, lane, component), expected[output][lane][component]));
            }
        }
    }

    const auto partial = f.Run(BakeMaterialLanes - 1, BakeMaterialBatchKind::PointQuad);
    CHECK(!partial && partial.Error() == ErrorCode::InvalidArgument);
}

} // namespace bake_point_quad_tests_file
