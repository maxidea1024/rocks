#include "SectionTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <ProceduralMesh/SectionSlice.h>
#include <ProceduralMesh/SliceCap.h>
#include <TestSupport/Test.h>

// 구간 자르기 시험이다(Docs/Design/DynamicMesh 3.4·3.7절). 자른 면까지 더해 닫힌 메시의 부피로
// 잰다.
using namespace rocks;
namespace section_slice_tests_file {
namespace {

using procedural_mesh_test::AppendBox;
using procedural_mesh_test::FrontsMatchNormals;
using procedural_mesh_test::OpenArea;
using procedural_mesh_test::SignedVolume;

// 같은 씨앗이면 같은 값을 내는 작은 난수다.
class SmallRandom {
public:
    // -1–1 값이다.
    double Next() noexcept {
        state_ = state_ * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<double>(state_ >> 40) / static_cast<double>(1ull << 23) - 1.0;
    }

private:
    uint64 state_ = 20261226;
};

// 상자를 쌓은 덩어리다. 맞닿은 벽은 만들지 않는다.
class BoxStack {
public:
    static constexpr int32 Extent = 4;
    static constexpr float BoxSize = 20.0f;

    void FillRandomly(SmallRandom& random) noexcept {
        for (bool& filled : filled_) {
            filled = random.Next() < 0.2;
        }
    }

    double Volume() const noexcept {
        double volume = 0.0;
        for (const bool filled : filled_) {
            volume += filled ? static_cast<double>(BoxSize * BoxSize * BoxSize) : 0.0;
        }

        return volume;
    }

    bool AddTo(ProceduralMeshSection& section) const noexcept {
        for (int32 z = 0; z < Extent; ++z) {
            for (int32 y = 0; y < Extent; ++y) {
                for (int32 x = 0; x < Extent; ++x) {
                    if (IsFilled(x, y, z) && !AddBox(x, y, z, section)) {
                        return false;
                    }
                }
            }
        }

        return true;
    }

private:
    static constexpr int32 BoxCount = Extent * Extent * Extent;

    bool IsFilled(int32 x, int32 y, int32 z) const noexcept {
        return x >= 0 && y >= 0 && z >= 0 && x < Extent && y < Extent && z < Extent &&
               filled_[(z * Extent + y) * Extent + x];
    }

    bool AddBox(int32 x, int32 y, int32 z, ProceduralMeshSection& section) const noexcept {
        const int32 cell[] = {x, y, z};
        for (int32 axis = 0; axis < 3; ++axis) {
            for (int32 side = 0; side < 2; ++side) {
                int32 beside[] = {x, y, z};
                beside[axis] += side * 2 - 1;
                if (!IsFilled(beside[0], beside[1], beside[2]) &&
                    !AddFace(cell, axis, side, section)) {
                    return false;
                }
            }
        }

        return true;
    }

    // 상자의 한 면을 더한다. 앞면은 바깥을 본다.
    bool AddFace(const int32 (&cell)[3], int32 axis, int32 side,
                 ProceduralMeshSection& section) const noexcept {
        const int32 around[] = {0, 1, 1, 0};
        const int32 up[] = {0, 0, 1, 1};
        const auto base = static_cast<uint32>(section.vertices.Size());
        ProceduralMeshVertex vertices[4];
        for (usize corner = 0; corner < 4; ++corner) {
            float values[3] = {};
            values[axis] = static_cast<float>(cell[axis] + side) * BoxSize;
            values[(axis + 1) % 3] =
                static_cast<float>(cell[(axis + 1) % 3] + around[corner]) * BoxSize;
            values[(axis + 2) % 3] =
                static_cast<float>(cell[(axis + 2) % 3] + up[corner]) * BoxSize;
            vertices[corner].position = Vec3(values[0], values[1], values[2]);
            float normal[3] = {};
            normal[axis] = side == 1 ? 1.0f : -1.0f;
            vertices[corner].normal = Vec3(normal[0], normal[1], normal[2]);
        }

        const Vec3d front = procedural_mesh_test::FrontVector(
            vertices[0].position, vertices[1].position, vertices[2].position);
        const bool flip = Dot(front, Vec3d(vertices[0].normal)) < 0.0;
        const uint32 indices[] = {base, base + (flip ? 2u : 1u), base + (flip ? 1u : 2u),
                                  base, base + (flip ? 3u : 2u), base + (flip ? 2u : 3u)};
        return section.vertices.TryAppend(Span<const ProceduralMeshVertex>(vertices)).IsOk() &&
               section.indices.TryAppend(Span<const uint32>(indices)).IsOk();
    }

    bool filled_[BoxCount] = {};
};

struct SlicedPair {
    explicit SlicedPair(Allocator& allocator) noexcept
        : kept(allocator), other(allocator), edges(allocator) {
    }

    // 자르고 두 조각에 자른 면을 더한다.
    bool Run(const ProceduralMeshSection& source, const Plane<double>& plane) noexcept {
        if (!SliceSection(source, plane, kept, &other, edges)) {
            return false;
        }

        firstCapVertex = kept.vertices.Size();
        firstCapIndex = kept.indices.Size();
        return AppendSliceCap(edges.View(), plane, kept, report).IsOk() &&
               AppendFlippedCap(kept, firstCapVertex, firstCapIndex, other).IsOk();
    }

    ProceduralMeshSection kept;
    ProceduralMeshSection other;
    Array<SectionSliceEdge> edges;
    SliceCapReport report;
    usize firstCapVertex = 0;
    usize firstCapIndex = 0;
};

} // namespace

TEST(SectionSlice_BoxHalvesKeepTheVolume) {
    SystemAllocator allocator;
    ProceduralMeshSection box(allocator);
    REQUIRE(AppendBox(Vec3(), Vec3(50.0f, 50.0f, 50.0f), false, box));
    box.collisionEnabled = true;
    box.visible = false;

    SlicedPair sliced(allocator);
    REQUIRE(sliced.Run(box, Plane<double>(Vec3d(0.0, 0.0, 1.0), 20.0)));
    CHECK(sliced.report.polygons == 1);
    CHECK(!sliced.report.IsIncomplete());
    CHECK(math::Abs(SignedVolume(sliced.kept) - 300000.0) < 1.0);
    CHECK(math::Abs(SignedVolume(sliced.other) - 700000.0) < 1.0);
    CHECK(FrontsMatchNormals(sliced.kept, 0));
    CHECK(FrontsMatchNormals(sliced.other, 0));
    CHECK(sliced.kept.collisionEnabled);
    CHECK(!sliced.kept.visible);
    CHECK(sliced.other.collisionEnabled);
    CHECK(!sliced.other.visible);

    // 옆면 넷에 삼각형 둘씩, 삼각형마다 선 하나다.
    CHECK(sliced.edges.Size() == 8);
    // 남는 쪽: 윗면 4 + 옆면 위쪽 8, 옆면마다 자른 모서리 셋. 대각선 모서리는 나눠 쓴다.
    CHECK(sliced.firstCapVertex == 24);
}

TEST(SectionSlice_RandomPlanesKeepTheVolume) {
    SystemAllocator allocator;
    ProceduralMeshSection box(allocator);
    REQUIRE(AppendBox(Vec3(3.0f, -4.0f, 5.0f), Vec3(20.0f, 30.0f, 40.0f), false, box));
    const double whole = SignedVolume(box);
    SmallRandom random;
    for (usize attempt = 0; attempt < 64; ++attempt) {
        const Vec3d normal(random.Next(), random.Next(), random.Next());
        const Vec3d point(3.0 + random.Next() * 15.0, -4.0 + random.Next() * 25.0,
                          5.0 + random.Next() * 35.0);
        auto plane = Plane<double>::TryFromPointNormal(point, normal);
        if (!plane) {
            continue;
        }

        SlicedPair sliced(allocator);
        REQUIRE(sliced.Run(box, plane.Value()));
        CHECK(!sliced.report.IsIncomplete());
        // 부피의 합은 자른 면이 빠져도 같으므로 두 조각이 닫혔는지도 본다.
        CHECK(OpenArea(sliced.kept) < 0.1);
        CHECK(OpenArea(sliced.other) < 0.1);
        const double kept = SignedVolume(sliced.kept);
        const double other = SignedVolume(sliced.other);
        CHECK(kept >= 0.0);
        CHECK(other >= 0.0);
        CHECK(math::Abs(kept + other - whole) < whole * 1.0e-4);
        CHECK(FrontsMatchNormals(sliced.kept, 0));
        CHECK(FrontsMatchNormals(sliced.other, 0));
    }
}

TEST(SectionSlice_BlockWithCavitiesKeepsTheVolume) {
    SystemAllocator allocator;
    // 안에 빈 상자 27개가 있는 덩어리다. 자른 면은 구멍이 여럿인 다각형 하나다.
    ProceduralMeshSection block(allocator);
    REQUIRE(AppendBox(Vec3(), Vec3(50.0f, 50.0f, 50.0f), false, block));
    for (int32 cavity = 0; cavity < 27; ++cavity) {
        const Vec3 center(static_cast<float>(cavity % 3 - 1) * 30.0f,
                          static_cast<float>(cavity / 3 % 3 - 1) * 30.0f,
                          static_cast<float>(cavity / 9 - 1) * 30.0f);
        REQUIRE(AppendBox(center, Vec3(12.0f, 10.0f, 8.0f), true, block));
    }

    const double whole = SignedVolume(block);
    CHECK(math::Abs(whole - (1000000.0 - 27.0 * 7680.0)) < 1.0);
    SmallRandom random;
    usize mostHoles = 0;
    for (usize attempt = 0; attempt < 48; ++attempt) {
        auto plane = Plane<double>::TryFromPointNormal(
            Vec3d(random.Next(), random.Next(), random.Next()) * 30.0,
            Vec3d(random.Next(), random.Next(), random.Next()));
        REQUIRE(plane);
        SlicedPair sliced(allocator);
        REQUIRE(sliced.Run(block, plane.Value()));
        CHECK(!sliced.report.IsIncomplete());
        // 부피의 합은 자른 면이 빠져도 같으므로 두 조각이 닫혔는지도 본다.
        CHECK(OpenArea(sliced.kept) < 0.1);
        CHECK(OpenArea(sliced.other) < 0.1);
        CHECK(sliced.report.polygons == 1);
        mostHoles = math::Max(mostHoles, sliced.report.holes);
        CHECK(math::Abs(SignedVolume(sliced.kept) + SignedVolume(sliced.other) - whole) <
              whole * 1.0e-4);
        CHECK(FrontsMatchNormals(sliced.kept, sliced.firstCapIndex));
    }

    CHECK(mostHoles >= 8);
}

TEST(SectionSlice_RandomBoxStacksKeepTheVolume) {
    SystemAllocator allocator;
    // 모서리와 꼭짓점으로만 닿은 상자가 많다. 셋 가운데 하나는 격자의 꼭짓점을 지나는 대각 평면이라
    // 자른 선이 한 점에 여럿 모인다.
    const Vec3d diagonals[] = {Vec3d(1.0, 1.0, 1.0), Vec3d(1.0, 1.0, 0.0), Vec3d(1.0, -1.0, 0.0),
                               Vec3d(0.0, 1.0, 1.0), Vec3d(1.0, 1.0, 2.0)};
    SmallRandom random;
    for (usize attempt = 0; attempt < 150; ++attempt) {
        BoxStack stack;
        stack.FillRandomly(random);
        ProceduralMeshSection boxes(allocator);
        REQUIRE(stack.AddTo(boxes));
        CHECK(math::Abs(SignedVolume(boxes) - stack.Volume()) < 1.0);

        const Vec3d normal = attempt % 3 == 0 ? diagonals[attempt / 3 % 5]
                                              : Vec3d(random.Next(), random.Next(), random.Next());
        const Vec3d point = attempt % 3 == 0
                                ? Vec3d(40.0, 40.0, 40.0)
                                : Vec3d(random.Next(), random.Next(), random.Next()) * 25.0 +
                                      Vec3d(40.0, 40.0, 40.0);
        auto plane = Plane<double>::TryFromPointNormal(point, normal);
        REQUIRE(plane);
        SlicedPair sliced(allocator);
        REQUIRE(sliced.Run(boxes, plane.Value()));
        CHECK(!sliced.report.IsIncomplete());
        CHECK(OpenArea(sliced.kept) < 0.5);
        CHECK(OpenArea(sliced.other) < 0.5);
        CHECK(math::Abs(SignedVolume(sliced.kept) + SignedVolume(sliced.other) - stack.Volume()) <
              stack.Volume() * 1.0e-4 + 1.0);
        CHECK(FrontsMatchNormals(sliced.kept, sliced.firstCapIndex));
    }
}

TEST(SectionSlice_TouchingBoxesKeepTheVolume) {
    SystemAllocator allocator;
    // 면을 맞댄 상자 여덟이다. 자른 선이 맞닿은 면에서 두 번씩 겹친다.
    ProceduralMeshSection boxes(allocator);
    for (int32 box = 0; box < 8; ++box) {
        const Vec3 center(static_cast<float>(box % 2) * 20.0f - 10.0f,
                          static_cast<float>(box / 2 % 2) * 20.0f - 10.0f,
                          static_cast<float>(box / 4) * 20.0f - 10.0f);
        REQUIRE(AppendBox(center, Vec3(10.0f, 10.0f, 10.0f), false, boxes));
    }

    const double whole = SignedVolume(boxes);
    SmallRandom random;
    for (usize attempt = 0; attempt < 32; ++attempt) {
        auto plane = Plane<double>::TryFromPointNormal(
            Vec3d(random.Next(), random.Next(), random.Next()) * 12.0,
            Vec3d(random.Next(), random.Next(), random.Next()));
        REQUIRE(plane);
        SlicedPair sliced(allocator);
        REQUIRE(sliced.Run(boxes, plane.Value()));
        CHECK(!sliced.report.IsIncomplete());
        // 부피의 합은 자른 면이 빠져도 같으므로 두 조각이 닫혔는지도 본다.
        CHECK(OpenArea(sliced.kept) < 0.1);
        CHECK(OpenArea(sliced.other) < 0.1);
        CHECK(math::Abs(SignedVolume(sliced.kept) + SignedVolume(sliced.other) - whole) <
              whole * 1.0e-4);
    }
}

TEST(SectionSlice_PlaneThroughVertices) {
    SystemAllocator allocator;
    ProceduralMeshSection box(allocator);
    REQUIRE(AppendBox(Vec3(), Vec3(50.0f, 50.0f, 50.0f), false, box));

    // 대각선 평면은 꼭짓점 넷 위를 지난다.
    auto diagonal = Plane<double>::TryFromPointNormal(Vec3d(), Vec3d(1.0, 1.0, 0.0));
    REQUIRE(diagonal);
    SlicedPair halves(allocator);
    REQUIRE(halves.Run(box, diagonal.Value()));
    CHECK(!halves.report.IsIncomplete());
    CHECK(math::Abs(SignedVolume(halves.kept) - 500000.0) < 1.0);
    CHECK(math::Abs(SignedVolume(halves.other) - 500000.0) < 1.0);

    // 아랫면 위의 평면이다. 아랫면은 빠지고 자른 면이 그 자리를 메운다.
    SlicedPair bottom(allocator);
    REQUIRE(bottom.Run(box, Plane<double>(Vec3d(0.0, 0.0, 1.0), -50.0)));
    CHECK(!bottom.report.IsIncomplete());
    CHECK(math::Abs(SignedVolume(bottom.kept) - 1000000.0) < 1.0);
    CHECK(math::Abs(SignedVolume(bottom.other)) < 1.0);
}

TEST(SectionSlice_EverythingOnOneSide) {
    SystemAllocator allocator;
    ProceduralMeshSection box(allocator);
    REQUIRE(AppendBox(Vec3(), Vec3(50.0f, 50.0f, 50.0f), false, box));

    ProceduralMeshSection kept(allocator);
    ProceduralMeshSection other(allocator);
    Array<SectionSliceEdge> edges(allocator);
    REQUIRE(SliceSection(box, Plane<double>(Vec3d(0.0, 0.0, 1.0), -60.0), kept, &other, edges));
    CHECK(kept.vertices.Size() == 24);
    CHECK(kept.indices.Size() == 36);
    CHECK(other.vertices.IsEmpty());
    CHECK(other.indices.IsEmpty());
    CHECK(edges.IsEmpty());

    REQUIRE(SliceSection(box, Plane<double>(Vec3d(0.0, 0.0, 1.0), 60.0), kept, &other, edges));
    CHECK(kept.vertices.IsEmpty());
    CHECK(other.vertices.Size() == 24);
    CHECK(other.indices.Size() == 36);
    CHECK(edges.IsEmpty());

    // 면이 평면에 닿기만 하면(거리 0) 빠지는 쪽이고 선이 없다.
    REQUIRE(SliceSection(box, Plane<double>(Vec3d(0.0, 0.0, 1.0), 50.0), kept, &other, edges));
    CHECK(kept.vertices.IsEmpty());
    CHECK(edges.IsEmpty());
}

TEST(SectionSlice_InterpolatesFromTheKeptSide) {
    SystemAllocator allocator;
    ProceduralMeshSection source(allocator);
    ProceduralMeshVertex top;
    top.position = Vec3(0.0f, 0.0f, 30.0f);
    top.normal = Vec3(1.0f, 0.0f, 0.0f);
    top.tangent = ProceduralMeshTangent(Vec3(0.0f, 1.0f, 0.0f), true);
    top.color = Color(200, 0, 10, 255);
    top.uv0 = Vec2(0.0f, 0.0f);
    top.uv1 = Vec2(1.0f, 0.0f);
    top.uv2 = Vec2(2.0f, 0.0f);
    top.uv3 = Vec2(3.0f, 0.0f);
    ProceduralMeshVertex low;
    low.position = Vec3(0.0f, 0.0f, -10.0f);
    low.normal = Vec3(0.0f, 1.0f, 0.0f);
    low.tangent = ProceduralMeshTangent(Vec3(1.0f, 0.0f, 0.0f), false);
    low.color = Color(0, 101, 20, 255);
    low.uv0 = Vec2(4.0f, 4.0f);
    low.uv1 = Vec2(5.0f, 4.0f);
    low.uv2 = Vec2(6.0f, 4.0f);
    low.uv3 = Vec2(7.0f, 4.0f);
    ProceduralMeshVertex side = low;
    side.position = Vec3(0.0f, 40.0f, -10.0f);
    REQUIRE(source.vertices.TryPushBack(top));
    REQUIRE(source.vertices.TryPushBack(low));
    REQUIRE(source.vertices.TryPushBack(side));
    const uint32 indices[] = {0, 1, 2};
    REQUIRE(source.indices.TryAppend(Span<const uint32>(indices)));

    // 거리는 30과 -10이므로 남는 쪽에서 3/4 자리다.
    ProceduralMeshSection kept(allocator);
    ProceduralMeshSection other(allocator);
    Array<SectionSliceEdge> edges(allocator);
    REQUIRE(SliceSection(source, Plane<double>(Vec3d(0.0, 0.0, 1.0), 0.0), kept, &other, edges));
    REQUIRE(kept.vertices.Size() == 3);
    REQUIRE(other.vertices.Size() == 4);
    CHECK(kept.indices.Size() == 3);
    CHECK(other.indices.Size() == 6);
    CHECK(edges.Size() == 1);

    const ProceduralMeshVertex& cut = kept.vertices[1];
    CHECK(cut.position.Equals(Vec3(0.0f, 0.0f, 0.0f), 1.0e-5f));
    CHECK(cut.normal.Equals(Vec3(0.25f, 0.75f, 0.0f).NormalizedOr(Vec3()), 1.0e-5f));
    CHECK(cut.tangent.direction.Equals(Vec3(0.75f, 0.25f, 0.0f).NormalizedOr(Vec3()), 1.0e-5f));
    CHECK(cut.tangent.flipBitangent);
    // 75.75는 버림한다.
    CHECK(cut.color == Color(50, 75, 17, 255));
    CHECK(cut.uv0.Equals(Vec2(3.0f, 3.0f), 1.0e-5f));
    CHECK(cut.uv1.Equals(Vec2(4.0f, 3.0f), 1.0e-5f));
    CHECK(cut.uv2.Equals(Vec2(5.0f, 3.0f), 1.0e-5f));
    CHECK(cut.uv3.Equals(Vec2(6.0f, 3.0f), 1.0e-5f));
    CHECK(other.vertices[2] == cut);
}

TEST(SectionSlice_OpposingNormalsKeepTheKeptValue) {
    SystemAllocator allocator;
    ProceduralMeshSection source(allocator);
    ProceduralMeshVertex vertex;
    vertex.position = Vec3(0.0f, 0.0f, 10.0f);
    REQUIRE(source.vertices.TryPushBack(vertex));
    vertex.position = Vec3(0.0f, 0.0f, -10.0f);
    vertex.normal = Vec3(0.0f, 0.0f, -1.0f);
    REQUIRE(source.vertices.TryPushBack(vertex));
    vertex.position = Vec3(0.0f, 10.0f, -10.0f);
    REQUIRE(source.vertices.TryPushBack(vertex));
    const uint32 indices[] = {0, 1, 2};
    REQUIRE(source.indices.TryAppend(Span<const uint32>(indices)));

    ProceduralMeshSection kept(allocator);
    Array<SectionSliceEdge> edges(allocator);
    REQUIRE(SliceSection(source, Plane<double>(Vec3d(0.0, 0.0, 1.0), 0.0), kept, nullptr, edges));
    REQUIRE(kept.vertices.Size() == 3);
    CHECK(kept.vertices[1].normal == Vec3(0.0f, 0.0f, 1.0f));
}

TEST(SectionSlice_WritesOverTheSource) {
    SystemAllocator allocator;
    ProceduralMeshSection section(allocator);
    REQUIRE(AppendBox(Vec3(), Vec3(50.0f, 50.0f, 50.0f), false, section));
    section.collisionEnabled = true;
    ProceduralMeshSection other(allocator);
    Array<SectionSliceEdge> edges(allocator);
    const Plane<double> plane(Vec3d(1.0, 0.0, 0.0), 0.0);
    REQUIRE(SliceSection(section, plane, section, &other, edges));
    CHECK(section.collisionEnabled);

    SliceCapReport report;
    REQUIRE(AppendSliceCap(edges.View(), plane, section, report));
    CHECK(math::Abs(SignedVolume(section) - 500000.0) < 1.0);
    for (const ProceduralMeshVertex& vertex : other.vertices) {
        CHECK(vertex.position.x <= 0.0f);
    }
}

TEST(SectionSlice_RejectsBadInputAndKeepsOutput) {
    SystemAllocator allocator;
    ProceduralMeshSection box(allocator);
    REQUIRE(AppendBox(Vec3(), Vec3(50.0f, 50.0f, 50.0f), false, box));
    ProceduralMeshSection kept(allocator);
    REQUIRE(AppendBox(Vec3(), Vec3(1.0f, 1.0f, 1.0f), false, kept));
    Array<SectionSliceEdge> edges(allocator);
    REQUIRE(edges.TryPushBack(SectionSliceEdge{}));
    const Plane<double> plane(Vec3d(0.0, 0.0, 1.0), 0.0);

    CHECK(
        SliceSection(box, Plane<double>(Vec3d(0.0, 0.0, 2.0), 0.0), kept, nullptr, edges).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(SliceSection(box, plane, kept, &kept, edges).Error() == ErrorCode::InvalidArgument);

    box.indices[0] = 24;
    CHECK(SliceSection(box, plane, kept, nullptr, edges).Error() == ErrorCode::InvalidArgument);
    box.indices[0] = 0;
    box.vertices[3].position.y = platform::PlatformMath::QuietNaN<float>();
    CHECK(SliceSection(box, plane, kept, nullptr, edges).Error() == ErrorCode::InvalidArgument);

    CHECK(kept.vertices.Size() == 24);
    CHECK(edges.Size() == 1);
}

} // namespace section_slice_tests_file
