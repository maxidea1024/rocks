// texel 표본점 시험(Docs/Design/Ignis 14.10.6·14.10.13절): 부분 위치와 덮음, 여백, 삼각형 하나·
// 함께 쓰는 변·UV 겹침·얇은 조각·퇴화, 음수 행렬식과 shading 법선을 본다.
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Estimate/BakeTexelPoints.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::bake_texel_points_tests_file {

namespace {

bool Near(const Vec3& actual, const Vec3& expected) noexcept {
    constexpr float Slack = 1.0e-3f;
    return (actual - expected).Length() <= Slack;
}

struct Corner {
    Vec3 position;
    Vec2 uv;
};

// 삼각형 하나씩 쌓아 할당 하나짜리 장면을 만든다. 법선은 모두 +Z다.
class SceneBuilder {
public:
    SceneBuilder(Allocator& allocator, uint32 resolution) noexcept : scene_(allocator) {
        BakeMesh* mesh = scene_.meshes.TryEmplaceBack(allocator).Value();
        (void)mesh;
        BakeInstance instance;
        instance.allocation = 0;
        (void)scene_.instances.TryPushBack(instance);
        BakeAllocation allocation;
        allocation.resolution = resolution;
        (void)scene_.allocations.TryPushBack(allocation);
    }

    BakeMesh& Mesh() noexcept {
        return scene_.meshes[0];
    }

    BakeInstance& Instance() noexcept {
        return scene_.instances[0];
    }

    // 렌더 메시의 앞면(+Z 쪽)이 되도록 a → b → c를 준다.
    bool AddTriangle(const Corner& a, const Corner& b, const Corner& c) noexcept {
        const Corner* const corners[] = {&a, &b, &c};
        for (const Corner* corner : corners) {
            const uint32 index = static_cast<uint32>(Mesh().positions.Size());
            if (!Mesh().positions.TryPushBack(corner->position) ||
                !Mesh().normals.TryPushBack(Vec3::UnitZ()) ||
                !Mesh().lightmapUvs.TryPushBack(corner->uv) || !Mesh().indices.TryPushBack(index)) {
                return false;
            }
        }

        return true;
    }

    // UV [0, 1]²를 채우는 100 × 100 바닥이다(대각선을 함께 쓰는 두 삼각형).
    bool AddFloor() noexcept {
        return AddChart(1.0f, 1.0f, false);
    }

    // UV [0, u] × [0, v]를 채우는 100 × 100 바닥이다. isMirrored면 U가 거꾸로다.
    bool AddChart(float u, float v, bool isMirrored) noexcept {
        const float left = isMirrored ? u : 0.0f;
        const float right = u - left;
        const Corner a{Vec3(0.0f, 0.0f, 0.0f), Vec2(left, 0.0f)};
        const Corner b{Vec3(100.0f, 0.0f, 0.0f), Vec2(right, 0.0f)};
        const Corner c{Vec3(100.0f, 100.0f, 0.0f), Vec2(right, v)};
        const Corner d{Vec3(0.0f, 100.0f, 0.0f), Vec2(left, v)};
        return AddTriangle(a, c, b) && AddTriangle(a, d, c);
    }

    const BakeScene& Scene() const noexcept {
        return scene_;
    }

    // 할당 전체다.
    BakeTexelRect Rect() const noexcept {
        return WholeBakeAllocation(scene_.allocations[0]);
    }

private:
    BakeScene scene_;
};

} // namespace

TEST(BakeTexelPoints_FloorFillsInnerTexels) {
    SystemAllocator allocator;
    constexpr uint32 Resolution = 6;
    SceneBuilder builder(allocator, Resolution);
    REQUIRE(builder.AddFloor());
    auto made = BuildTexelSamplePoints(builder.Scene(), 0, builder.Rect(), allocator);
    REQUIRE(made);
    const BakeTexelPoints& points = made.Value();
    REQUIRE(points.rect == builder.Rect());
    for (uint32 y = 0; y < Resolution; ++y) {
        for (uint32 x = 0; x < Resolution; ++x) {
            const uint32 texel = y * Resolution + x;
            const bool inner = x > 0 && y > 0 && x < Resolution - 1 && y < Resolution - 1;
            // 여백 texel은 비고 안쪽 texel은 대각선을 지나도 넷이 모두 찬다.
            CHECK(points.PointsOf(texel).Size() == (inner ? 4u : 0u));
            CHECK(points.coverage[texel] == (inner ? BakeTexelCoverageUnits : 0u));
            if (!inner) {
                continue;
            }

            Vec3 sum;
            for (const BakeTexelPoint& point : points.PointsOf(texel)) {
                sum += point.position;
                CHECK((point.geometricNormal == Vec3::UnitZ()));
                CHECK((point.shadingNormal == Vec3::UnitZ()));
            }

            // 네 위치의 평균은 texel 중심이다(안쪽 4 × 4칸, 한 칸 25 cm).
            CHECK(Near(sum * 0.25f, Vec3((x - 0.5f) * 25.0f, (y - 0.5f) * 25.0f, 0.0f)));
        }
    }

    const Span<const BakeTexelPoint> first = points.PointsOf(Resolution + 1);
    REQUIRE(first.Size() == 4);
    CHECK(Near(first[0].position, Vec3(0.375f * 25.0f, 0.125f * 25.0f, 0.0f)));
    CHECK(Near(first[1].position, Vec3(0.875f * 25.0f, 0.375f * 25.0f, 0.0f)));
    CHECK(Near(first[2].position, Vec3(0.125f * 25.0f, 0.625f * 25.0f, 0.0f)));
    CHECK(Near(first[3].position, Vec3(0.625f * 25.0f, 0.875f * 25.0f, 0.0f)));
}

TEST(BakeTexelPoints_SmallResolutionHasNoMargin) {
    SystemAllocator allocator;
    SceneBuilder builder(allocator, 2);
    REQUIRE(builder.AddFloor());
    auto made = BuildTexelSamplePoints(builder.Scene(), 0, builder.Rect(), allocator);
    REQUIRE(made);
    for (uint32 texel = 0; texel < 4; ++texel) {
        CHECK(made.Value().PointsOf(texel).Size() == 4);
    }
}

TEST(BakeTexelPoints_OverlapKeepsLowestTriangle) {
    SystemAllocator allocator;
    SceneBuilder builder(allocator, 4);
    REQUIRE(builder.AddFloor());
    // 같은 UV를 높이 50에서 다시 덮는다.
    const uint32 firstUpper = 2;
    REQUIRE(builder.AddFloor());
    for (usize index = firstUpper * 3; index < builder.Mesh().positions.Size(); ++index) {
        builder.Mesh().positions[index].z = 50.0f;
    }

    auto made = BuildTexelSamplePoints(builder.Scene(), 0, builder.Rect(), allocator);
    REQUIRE(made);
    for (const BakeTexelPoint& point : made.Value().points) {
        CHECK(point.triangle < firstUpper);
        CHECK(point.position.z == 0.0f);
    }
}

TEST(BakeTexelPoints_SliverUsesNearestPoint) {
    SystemAllocator allocator;
    SceneBuilder builder(allocator, 6);
    // 안쪽 좌표 y 1.02–1.04의 얇은 띠다. 부분 위치(0.125 간격) 사이에 들어 어느 것도 덮지 않는다.
    const Corner a{Vec3(0.0f, 0.0f, 0.0f), Vec2(0.0f, 1.02f / 4.0f)};
    const Corner b{Vec3(100.0f, 0.0f, 0.0f), Vec2(1.0f, 1.02f / 4.0f)};
    const Corner c{Vec3(100.0f, 1.0f, 0.0f), Vec2(1.0f, 1.04f / 4.0f)};
    const Corner d{Vec3(0.0f, 1.0f, 0.0f), Vec2(0.0f, 1.04f / 4.0f)};
    REQUIRE(builder.AddTriangle(a, c, b));
    REQUIRE(builder.AddTriangle(a, d, c));
    auto made = BuildTexelSamplePoints(builder.Scene(), 0, builder.Rect(), allocator);
    REQUIRE(made);
    const BakeTexelPoints& points = made.Value();
    uint32 filled = 0;
    for (uint32 texel = 0; texel < 36; ++texel) {
        filled += points.PointsOf(texel).Size() == 1 ? 1 : 0;
        CHECK(points.PointsOf(texel).Size() <= 1);
    }

    CHECK(filled == 4);
    const uint32 texel = 2 * 6 + 2;
    REQUIRE(points.PointsOf(texel).Size() == 1);
    CHECK(points.coverage[texel] == 1);
    // 중심(가로 37.5 cm)에서 가장 가까운 위쪽 변(세로 1 cm)에서 삼각형 안쪽으로 들인 점이다. 이
    // 자리의 삼각형은 세로 0.375–1 cm이고, 가로로는 멀리 가지 않는다.
    const Vec3& position = points.PointsOf(texel)[0].position;
    CHECK(math::Abs(position.x - 37.5f) < 0.1f);
    CHECK(position.y > 0.6f);
    CHECK(position.y < 0.8f);
}

// 차트의 끝이 texel에 조금만 걸치거나 부분 위치를 정확히 지나도 표본점은 면의 가장자리에 놓이지
// 않는다. 맞닿은 옆 벽 위의 점이 되지 않게 한다.
TEST(BakeTexelPoints_KeepsPointsOffChartEdges) {
    SystemAllocator allocator;
    // 안쪽 좌표의 차트 오른쪽 끝이다. 첫 값은 부분 위치를 덮지 않고, 둘째는 부분 위치 하나를
    // 지난다.
    constexpr float EdgeTexels[] = {2.05f, 2.125f};
    constexpr float Width = 100.0f;
    constexpr bool MirroredValues[] = {false, true};
    for (uint32 variant = 0; variant < 4; ++variant) {
        const float edge = EdgeTexels[variant / 2];
        const bool isMirrored = MirroredValues[variant % 2];
        SceneBuilder builder(allocator, 6);
        REQUIRE(builder.AddChart(edge / 4.0f, 1.0f, isMirrored));
        auto made = BuildTexelSamplePoints(builder.Scene(), 0, builder.Rect(), allocator);
        REQUIRE(made);
        // 오른쪽 끝 열의 둘째 칸이다.
        const Span<const BakeTexelPoint> points = made.Value().PointsOf(2 * 6 + 3);
        REQUIRE(points.Size() == 1);
        const float distance = isMirrored ? points[0].position.x : Width - points[0].position.x;
        const float inset = distance * edge / Width;
        CHECK(math::Abs(inset - 1.0f / 16) < 1.0e-3f);
    }
}

TEST(BakeTexelPoints_SkipsDegenerateTriangles) {
    SystemAllocator allocator;
    SceneBuilder builder(allocator, 6);
    const Corner a{Vec3(0.0f, 0.0f, 0.0f), Vec2(0.0f, 0.0f)};
    const Corner b{Vec3(50.0f, 0.0f, 0.0f), Vec2(1.0f, 0.0f)};
    const Corner c{Vec3(100.0f, 0.0f, 0.0f), Vec2(1.0f, 1.0f)};
    const Corner line{Vec3(0.0f, 100.0f, 0.0f), Vec2(0.5f, 0.5f)};
    // 장면 넓이 0과 UV 넓이 0이다.
    REQUIRE(builder.AddTriangle(a, c, b));
    REQUIRE(builder.AddTriangle(a, c, line));
    auto made = BuildTexelSamplePoints(builder.Scene(), 0, builder.Rect(), allocator);
    REQUIRE(made);
    CHECK(made.Value().points.IsEmpty());
}

TEST(BakeTexelPoints_MirroredInstanceKeepsFrontSide) {
    SystemAllocator allocator;
    SceneBuilder builder(allocator, 4);
    REQUIRE(builder.AddFloor());
    builder.Instance().localToWorld.axisX = Vec3(-2.0f, 0.0f, 0.0f);
    builder.Instance().localToWorld.translation = Vec3(0.0f, 0.0f, 7.0f);
    builder.Instance().flags = BakeInstanceFlagBit(BakeInstanceFlags::NegativeDeterminant);
    auto made = BuildTexelSamplePoints(builder.Scene(), 0, builder.Rect(), allocator);
    REQUIRE(made);
    REQUIRE(!made.Value().points.IsEmpty());
    for (const BakeTexelPoint& point : made.Value().points) {
        CHECK((point.geometricNormal == Vec3::UnitZ()));
        CHECK((point.shadingNormal == Vec3::UnitZ()));
        CHECK(point.position.z == 7.0f);
        CHECK(point.position.x < 0.0f);
    }
}

TEST(BakeTexelPoints_ShadingNormalFallsBackToGeometry) {
    SystemAllocator allocator;
    SceneBuilder builder(allocator, 4);
    REQUIRE(builder.AddFloor());
    // 비균등 축척에서는 역전치로 기울어진 법선을 옮긴다.
    for (Vec3& normal : builder.Mesh().normals) {
        normal = Vec3(0.6f, 0.0f, 0.8f);
    }

    builder.Instance().localToWorld.axisX = Vec3(2.0f, 0.0f, 0.0f);
    auto tilted = BuildTexelSamplePoints(builder.Scene(), 0, builder.Rect(), allocator);
    REQUIRE(tilted);
    REQUIRE(!tilted.Value().points.IsEmpty());
    const Vec3 expected = Vec3(0.3f, 0.0f, 0.8f).NormalizedOr(Vec3::UnitZ());
    CHECK(Near(tilted.Value().points[0].shadingNormal, expected));

    // 뒤집힌 법선은 쓰지 않는다.
    for (Vec3& normal : builder.Mesh().normals) {
        normal = Vec3(0.0f, 0.0f, -1.0f);
    }

    auto flipped = BuildTexelSamplePoints(builder.Scene(), 0, builder.Rect(), allocator);
    REQUIRE(flipped);
    CHECK((flipped.Value().points[0].shadingNormal == Vec3::UnitZ()));
}

TEST(BakeTexelPoints_RejectsBadAllocation) {
    SystemAllocator allocator;
    SceneBuilder builder(allocator, 4);
    REQUIRE(builder.AddFloor());
    CHECK(BuildTexelSamplePoints(builder.Scene(), 1, builder.Rect(), allocator).Error() ==
          ErrorCode::InvalidArgument);

    // 할당을 벗어난 사각형과 빈 사각형이다.
    const BakeTexelRect badRects[] = {{0, 0, 5, 4}, {3, 0, 2, 4}, {5, 0, 1, 1}, {0, 0, 0, 4}};
    for (const BakeTexelRect& rect : badRects) {
        CHECK(BuildTexelSamplePoints(builder.Scene(), 0, rect, allocator).Error() ==
              ErrorCode::InvalidArgument);
    }

    builder.Mesh().lightmapUvs.Clear();
    CHECK(BuildTexelSamplePoints(builder.Scene(), 0, builder.Rect(), allocator).Error() ==
          ErrorCode::InvalidArgument);
}

// 할당을 어떻게 나눠도 texel마다 표본점이 bit까지 같다.
void CheckTilesMatchWhole(const SceneBuilder& builder, Allocator& allocator) {
    const uint32 resolution = builder.Rect().width;
    constexpr uint32 Tile = 4;
    auto whole = BuildTexelSamplePoints(builder.Scene(), 0, builder.Rect(), allocator);
    REQUIRE(whole);
    for (uint32 tileY = 0; tileY < resolution; tileY += Tile) {
        for (uint32 tileX = 0; tileX < resolution; tileX += Tile) {
            const BakeTexelRect rect{tileX, tileY, math::Min(Tile, resolution - tileX),
                                     math::Min(Tile, resolution - tileY)};
            auto made = BuildTexelSamplePoints(builder.Scene(), 0, rect, allocator);
            REQUIRE(made);
            for (uint32 y = rect.y; y < rect.EndY(); ++y) {
                for (uint32 x = rect.x; x < rect.EndX(); ++x) {
                    const uint32 local = (y - rect.y) * rect.width + (x - rect.x);
                    const uint32 full = y * resolution + x;
                    CHECK(made.Value().coverage[local] == whole.Value().coverage[full]);
                    const Span<const BakeTexelPoint> actual = made.Value().PointsOf(local);
                    const Span<const BakeTexelPoint> expected = whole.Value().PointsOf(full);
                    REQUIRE(actual.Size() == expected.Size());
                    for (usize index = 0; index < actual.Size(); ++index) {
                        CHECK((actual[index].position == expected[index].position));
                        CHECK((actual[index].shadingNormal == expected[index].shadingNormal));
                    }
                }
            }
        }
    }
}

TEST(BakeTexelPoints_TilesMatchWholeAllocation) {
    SystemAllocator allocator;
    constexpr uint32 Resolution = 9;
    SceneBuilder floor(allocator, Resolution);
    REQUIRE(floor.AddFloor());
    CheckTilesMatchWhole(floor, allocator);

    // 끝이 texel에 조금 걸치고 대각선이 기울어, 가장 가까운 점과 변에서 띄운 점이 tile 경계 양쪽에
    // 생긴다. 둘째는 UV가 뒤집혔다.
    constexpr float U = 6.05f / 7.0f;
    constexpr float V = 3.05f / 7.0f;
    constexpr bool MirroredValues[] = {false, true};
    for (const bool isMirrored : MirroredValues) {
        SceneBuilder chart(allocator, Resolution);
        REQUIRE(chart.AddChart(U, V, isMirrored));
        CheckTilesMatchWhole(chart, allocator);
    }
}

} // namespace rocks::ignis::test::bake_texel_points_tests_file
