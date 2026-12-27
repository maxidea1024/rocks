#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <ProceduralMesh/ProceduralSectionBuild.h>
#include <TestSupport/Test.h>

// 구간 만들기와 갱신 시험이다(Docs/Design/DynamicMesh 3.1·3.7절).
using namespace rocks;
namespace procedural_section_build_tests_file {
namespace {

const Vec3 TrianglePositions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                                  Vec3(0.0f, 1.0f, 0.0f)};
const uint32 TriangleIndices[] = {0, 1, 2};

bool BuildTriangle(ProceduralMeshSection& section) noexcept {
    ProceduralMeshStreams streams;
    streams.positions = Span<const Vec3>(TrianglePositions);
    usize dropped = 0;
    return BuildProceduralSection(streams, Span<const uint32>(TriangleIndices), section, dropped)
        .IsOk();
}

} // namespace

TEST(ProceduralSection_BuildFillsMissingStreamsWithDefaults) {
    SystemAllocator allocator;
    ProceduralMeshSection section(allocator);
    section.collisionEnabled = true;
    section.visible = false;
    REQUIRE(BuildTriangle(section));
    REQUIRE(section.vertices.Size() == 3);
    CHECK(section.indices.Size() == 3);
    CHECK(section.vertices[1].position == Vec3(1.0f, 0.0f, 0.0f));
    CHECK(section.vertices[1].normal == Vec3(0.0f, 0.0f, 1.0f));
    CHECK(section.vertices[1].tangent == ProceduralMeshTangent());
    CHECK(section.vertices[1].color == Color(255, 255, 255, 255));
    CHECK(section.vertices[1].uv3 == Vec2());
    CHECK(section.collisionEnabled);
    CHECK(!section.visible);
}

TEST(ProceduralSection_BuildWritesEveryStream) {
    SystemAllocator allocator;
    ProceduralMeshSection section(allocator);
    const Vec3 normals[] = {Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f),
                            Vec3(0.0f, 0.0f, -1.0f)};
    const Color colors[] = {Color(1, 2, 3, 4), Color(5, 6, 7, 8), Color(9, 10, 11, 12)};
    const ProceduralMeshTangent tangents[] = {{Vec3(0.0f, 1.0f, 0.0f), true},
                                              {Vec3(1.0f, 0.0f, 0.0f), false},
                                              {Vec3(0.0f, 1.0f, 0.0f), false}};
    const Vec2 uvs[4][3] = {{Vec2(0.0f, 1.0f), Vec2(0.0f, 2.0f), Vec2(0.0f, 3.0f)},
                            {Vec2(1.0f, 1.0f), Vec2(1.0f, 2.0f), Vec2(1.0f, 3.0f)},
                            {Vec2(2.0f, 1.0f), Vec2(2.0f, 2.0f), Vec2(2.0f, 3.0f)},
                            {Vec2(3.0f, 1.0f), Vec2(3.0f, 2.0f), Vec2(3.0f, 3.0f)}};
    ProceduralMeshStreams streams;
    streams.positions = Span<const Vec3>(TrianglePositions);
    streams.normals = Span<const Vec3>(normals);
    streams.colors = Span<const Color>(colors);
    streams.tangents = Span<const ProceduralMeshTangent>(tangents);
    for (usize channel = 0; channel < ProceduralMeshStreams::UvChannelCount; ++channel) {
        streams.uvs[channel] = Span<const Vec2>(uvs[channel]);
    }

    usize dropped = 0;
    REQUIRE(BuildProceduralSection(streams, Span<const uint32>(TriangleIndices), section, dropped));
    CHECK(section.vertices[2].normal == normals[2]);
    CHECK(section.vertices[1].color == colors[1]);
    CHECK(section.vertices[0].tangent == tangents[0]);
    CHECK(section.vertices[2].uv0 == uvs[0][2]);
    CHECK(section.vertices[2].uv1 == uvs[1][2]);
    CHECK(section.vertices[2].uv2 == uvs[2][2]);
    CHECK(section.vertices[2].uv3 == uvs[3][2]);
}

TEST(ProceduralSection_BuildDropsRepeatedCorners) {
    SystemAllocator allocator;
    ProceduralMeshSection section(allocator);
    ProceduralMeshStreams streams;
    streams.positions = Span<const Vec3>(TrianglePositions);
    const uint32 indices[] = {0, 0, 1, 0, 1, 2, 1, 2, 1};
    usize dropped = 0;
    REQUIRE(BuildProceduralSection(streams, Span<const uint32>(indices), section, dropped));
    CHECK(dropped == 2);
    CHECK(section.indices.Size() == 3);
    CHECK(section.indices[2] == 2);
}

TEST(ProceduralSection_BuildRejectsBadInputAndKeepsTheSection) {
    SystemAllocator allocator;
    ProceduralMeshSection section(allocator);
    REQUIRE(BuildTriangle(section));

    ProceduralMeshStreams streams;
    streams.positions = Span<const Vec3>(TrianglePositions, 2);
    usize dropped = 7;
    CHECK(BuildProceduralSection(streams, Span<const uint32>(TriangleIndices), section, dropped)
              .Error() == ErrorCode::InvalidArgument);

    streams.positions = Span<const Vec3>(TrianglePositions);
    CHECK(BuildProceduralSection(streams, Span<const uint32>(TriangleIndices, 2), section, dropped)
              .Error() == ErrorCode::InvalidArgument);

    streams.normals = Span<const Vec3>(TrianglePositions, 2);
    CHECK(BuildProceduralSection(streams, Span<const uint32>(TriangleIndices), section, dropped)
              .Error() == ErrorCode::InvalidArgument);

    streams.normals = {};
    const Vec2 badUvs[] = {Vec2(), Vec2(platform::PlatformMath::QuietNaN<float>(), 0.0f), Vec2()};
    streams.uvs[2] = Span<const Vec2>(badUvs);
    CHECK(BuildProceduralSection(streams, Span<const uint32>(TriangleIndices), section, dropped)
              .Error() == ErrorCode::InvalidArgument);

    CHECK(dropped == 7);
    CHECK(section.vertices.Size() == 3);
    CHECK(section.indices.Size() == 3);
}

TEST(ProceduralSection_UpdateWritesOnlyGivenStreams) {
    SystemAllocator allocator;
    ProceduralMeshSection section(allocator);
    REQUIRE(BuildTriangle(section));

    const Color colors[] = {Color(1, 2, 3), Color(4, 5, 6), Color(7, 8, 9)};
    ProceduralMeshStreams streams;
    streams.colors = Span<const Color>(colors);
    REQUIRE(UpdateProceduralSection(streams, section));
    CHECK(section.vertices[2].color == colors[2]);
    CHECK(section.vertices[2].position == TrianglePositions[2]);

    // 하나라도 맞지 않으면 아무것도 쓰지 않는다.
    const Vec3 moved[] = {Vec3(5.0f, 0.0f, 0.0f), Vec3(6.0f, 0.0f, 0.0f), Vec3(7.0f, 0.0f, 0.0f)};
    streams.positions = Span<const Vec3>(moved);
    streams.colors = Span<const Color>(colors, 2);
    CHECK(UpdateProceduralSection(streams, section).Error() == ErrorCode::InvalidArgument);
    CHECK(section.vertices[0].position == TrianglePositions[0]);

    streams.colors = {};
    REQUIRE(UpdateProceduralSection(streams, section));
    CHECK(section.vertices[0].position == moved[0]);
    CHECK(section.vertices[0].color == colors[0]);
}

} // namespace procedural_section_build_tests_file
