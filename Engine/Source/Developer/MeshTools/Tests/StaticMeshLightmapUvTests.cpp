#include "LightmapUvTestSupport.h"
#include "MeshToolsTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <MeshSource/Tests/MeshSourceTestSupport.h>

// 정적 메시 빌드의 라이트맵 UV 단계 시험이다(Docs/Design/Ignis 14.7.2·14.7.5절 IG2b): 결과 채널
// 번호와 채널 규칙(src 자름, dst 늘림·자름·중간 채널 0, 채널이 가득 참), UV 속성 없음, 배치 실패
// 경고, 생성 끔, 설정 범위 검사, 결과 채널 겹침 0.
using namespace rocks;
namespace static_mesh_lightmap_uv_tests_file {

using namespace rocks::mesh_tools_test;

// 정육면체 한 변이다(cm).
constexpr float CubeSize = 100.0f;

// 기본 설정의 결과 채널이다(dstLightmapIndex 기본값 1).
constexpr uint32 DefaultLightmapChannel = 1;

// 렌더 정점 vertex의 채널 channel UV다.
Vec2 RenderUv(const StaticMeshBuildResult& built, uint32 channel, uint32 vertex) noexcept {
    return built.texCoords[static_cast<usize>(channel) * built.VertexCount() + vertex];
}

// 채널 channel의 UV가 모두 [0, 1] 안인지다.
bool ChannelInUnitSquare(const StaticMeshBuildResult& built, uint32 channel) noexcept {
    for (uint32 vertex = 0; vertex < built.VertexCount(); ++vertex) {
        const Vec2 uv = RenderUv(built, channel, vertex);
        if (!(uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f)) {
            return false;
        }
    }

    return true;
}

// 채널 channel의 UV가 모두 0인지다.
bool ChannelZero(const StaticMeshBuildResult& built, uint32 channel) noexcept {
    for (uint32 vertex = 0; vertex < built.VertexCount(); ++vertex) {
        const Vec2 uv = RenderUv(built, channel, vertex);
        if (uv.x != 0.0f || uv.y != 0.0f) {
            return false;
        }
    }

    return true;
}

// a의 채널 channelA와 b의 채널 channelB가 bit까지 같은지다(정점 수가 같아야 한다).
bool SameChannel(const StaticMeshBuildResult& a, uint32 channelA, const StaticMeshBuildResult& b,
                 uint32 channelB) noexcept {
    if (a.VertexCount() != b.VertexCount()) {
        return false;
    }

    return platform::MemoryEquals(
        a.texCoords.Data() + static_cast<usize>(channelA) * a.VertexCount(),
        b.texCoords.Data() + static_cast<usize>(channelB) * b.VertexCount(),
        a.VertexCount() * sizeof(Vec2));
}

// 결과 채널 channel에서 서로 다른 삼각형 내부가 겹치는 수다(공용 독립 판정).
uint32 ChannelOverlaps(const StaticMeshBuildResult& built, uint32 channel) noexcept {
    const uint32 triangles = static_cast<uint32>(built.indices.Size() / 3);
    Array<uint32> groups(built.indices.GetAllocator());
    for (uint32 triangle = 0; triangle < triangles; ++triangle) {
        if (!groups.TryPushBack(triangle)) {
            return NumericLimits<uint32>::Max();
        }
    }

    const auto uv = [&built, channel](uint32 triangle, uint32 k) noexcept {
        return RenderUv(built, channel, built.indices[3 * static_cast<usize>(triangle) + k]);
    };
    return lightmap_uv_test::CountGroupOverlaps(uv, groups.View());
}

// 경고 가운데 code인 첫 경고다(없으면 null).
const MeshDiagnostic* FindWarning(const StaticMeshBuildResult& built,
                                  AssetDiagnosticCode code) noexcept {
    for (const MeshDiagnostic& warning : built.warnings) {
        if (warning.code == code) {
            return &warning;
        }
    }

    return nullptr;
}

// 기본 설정(생성 켬, dst 1)의 정육면체: 결과 채널 1이 늘어나고, 원본 채널 0은 그대로, 결과 채널은
// [0, 1] 안에서 겹치지 않고, 두 번 빌드하면 bit가 같다.
TEST(StaticMeshLightmapUv_CubeDefaults) {
    SystemAllocator allocator;
    MeshSource mesh(allocator);
    REQUIRE(BuildCube(mesh, CubeSize));
    StaticMeshBuildResult built(allocator);
    REQUIRE(BuildStaticMeshLod(InputFor(mesh), built));
    REQUIRE(built.texCoordChannels == 2);
    CHECK(ChannelInUnitSquare(built, DefaultLightmapChannel));
    CHECK(ChannelOverlaps(built, DefaultLightmapChannel) == 0);
    CHECK(FindWarning(built, AssetDiagnosticCode::LightmapUvPackFailed) == nullptr);
    for (uint32 vertex = 0; vertex < built.VertexCount(); ++vertex) {
        const Vec2 uv = RenderUv(built, 0, vertex);
        CHECK((uv.x == 0.0f || uv.x == 1.0f) && (uv.y == 0.0f || uv.y == 1.0f));
    }

    StaticMeshBuildResult again(allocator);
    REQUIRE(BuildStaticMeshLod(InputFor(mesh), again));
    CHECK(SameChannel(built, DefaultLightmapChannel, again, DefaultLightmapChannel));

    // 생성을 끄면 원본 채널 수 그대로다.
    StaticMeshBuildInput off = InputFor(mesh);
    off.settings.generateLightmapUVs = false;
    StaticMeshBuildResult plain(allocator);
    REQUIRE(BuildStaticMeshLod(off, plain));
    CHECK(plain.texCoordChannels == 1);
}

// 채널 규칙(UE MeshDescriptionHelper.cpp:104–121): src가 채널 수 밖이면 0, dst가 채널 수 밖이면
// min(dst, 7) + 1까지 늘리고 첫 빈 채널에 쓴다(사이 채널은 0).
TEST(StaticMeshLightmapUv_ChannelRules) {
    SystemAllocator allocator;
    MeshSource mesh(allocator);
    REQUIRE(BuildCube(mesh, CubeSize));
    StaticMeshBuildResult reference(allocator);
    REQUIRE(BuildStaticMeshLod(InputFor(mesh), reference));

    StaticMeshBuildInput source = InputFor(mesh);
    source.settings.srcLightmapIndex = 5;
    StaticMeshBuildResult clampedSource(allocator);
    REQUIRE(BuildStaticMeshLod(source, clampedSource));
    CHECK(clampedSource.texCoordChannels == 2);
    CHECK(SameChannel(clampedSource, 1, reference, 1));

    StaticMeshBuildInput far = InputFor(mesh);
    far.settings.dstLightmapIndex = 4;
    StaticMeshBuildResult grown(allocator);
    REQUIRE(BuildStaticMeshLod(far, grown));
    REQUIRE(grown.texCoordChannels == 5);
    CHECK(SameChannel(grown, 1, reference, 1));
    for (uint32 channel = 2; channel < 5; ++channel) {
        CHECK(ChannelZero(grown, channel));
    }

    StaticMeshBuildInput beyond = InputFor(mesh);
    beyond.settings.dstLightmapIndex = 20;
    StaticMeshBuildResult capped(allocator);
    REQUIRE(BuildStaticMeshLod(beyond, capped));
    REQUIRE(capped.texCoordChannels == MeshMaxTexCoords);
    CHECK(SameChannel(capped, 1, reference, 1));
    for (uint32 channel = 2; channel < MeshMaxTexCoords; ++channel) {
        CHECK(ChannelZero(capped, channel));
    }
}

// 원본에 있는 채널을 dst로 고르면 그 채널을 덮어쓰고, 채널이 이미 최대 수면 마지막 채널에 쓴다.
TEST(StaticMeshLightmapUv_ExistingChannels) {
    SystemAllocator allocator;
    MeshSource two(allocator);
    REQUIRE(mesh_source_test::BuildQuad(two));
    REQUIRE(PlanarUvs(two, CubeSize, 2) != MeshNoAttribute);
    StaticMeshBuildResult built(allocator);
    REQUIRE(BuildStaticMeshLod(InputFor(two), built));
    REQUIRE(built.texCoordChannels == 2);
    CHECK(ChannelInUnitSquare(built, 0));
    // 원본 채널 1은 u가 1–2(PlanarUvs 채널 오프셋)였고 배치 결과로 바뀌었다.
    CHECK(ChannelInUnitSquare(built, 1));

    MeshSource full(allocator);
    REQUIRE(mesh_source_test::BuildQuad(full));
    REQUIRE(PlanarUvs(full, CubeSize, MeshMaxTexCoords) != MeshNoAttribute);
    StaticMeshBuildInput input = InputFor(full);
    input.settings.dstLightmapIndex = 9;
    StaticMeshBuildResult last(allocator);
    REQUIRE(BuildStaticMeshLod(input, last));
    REQUIRE(last.texCoordChannels == MeshMaxTexCoords);
    CHECK(ChannelInUnitSquare(last, MeshMaxTexCoords - 1));
    // 채널 6은 원본 그대로다(u = x/100 + 6).
    CHECK(RenderUv(last, MeshMaxTexCoords - 2, 0).x >= 6.0f);
}

// UV 속성이 없는 원본: 채널은 늘리고(0 UV로 chart를 찾아 면적 0 — UE와 같다) 배치 실패 경고를
// 남긴 채 빌드는 성공한다. 결과 채널은 0이다.
TEST(StaticMeshLightmapUv_NoUvAttribute) {
    SystemAllocator allocator;
    MeshSource mesh(allocator);
    REQUIRE(mesh_source_test::BuildQuad(mesh));
    StaticMeshBuildResult built(allocator);
    REQUIRE(BuildStaticMeshLod(InputFor(mesh), built));
    REQUIRE(built.texCoordChannels == 2);
    CHECK(ChannelZero(built, 0));
    CHECK(ChannelZero(built, 1));
    const MeshDiagnostic* failed = FindWarning(built, AssetDiagnosticCode::LightmapUvPackFailed);
    REQUIRE(failed != nullptr);
    CHECK(failed->issue == MeshIssue::LightmapUvPackFailed);
    // 사유 1(면적 0), chart 하나.
    CHECK(failed->index == 1);
    CHECK(failed->count == 1);
}

// chart 수가 배치 격자보다 많으면(설정 3 → 배치 해상도 1) 경고를 남기고 결과 채널을 쓰지 않는다
// (새 채널이라 0). 정육면체는 이웃 면의 공유 모서리 UV가 같은 곳에서 묶여 chart가 면 수보다 적다.
TEST(StaticMeshLightmapUv_TooManyCharts) {
    SystemAllocator allocator;
    MeshSource mesh(allocator);
    REQUIRE(BuildCube(mesh, CubeSize));
    StaticMeshBuildInput input = InputFor(mesh);
    input.settings.minLightmapResolution = 3;
    StaticMeshBuildResult built(allocator);
    REQUIRE(BuildStaticMeshLod(input, built));
    REQUIRE(built.texCoordChannels == 2);
    CHECK(ChannelZero(built, 1));
    const MeshDiagnostic* failed = FindWarning(built, AssetDiagnosticCode::LightmapUvPackFailed);
    REQUIRE(failed != nullptr);
    CHECK(failed->index == 0);
    CHECK(failed->count > 1);
}

// 설정 범위: 해상도 3–2048, 채널 번호 0 이상. 생성을 끄면 보지 않는다.
TEST(StaticMeshLightmapUv_InvalidSettings) {
    SystemAllocator allocator;
    MeshSource mesh(allocator);
    REQUIRE(BuildCube(mesh, CubeSize));
    struct Case {
        int32 resolution;
        int32 source;
        int32 destination;
        MeshBuildSettingField field;
    };
    const Case cases[] = {
        {2, 0, 1, MeshBuildSettingField::MinLightmapResolution},
        {2049, 0, 1, MeshBuildSettingField::MinLightmapResolution},
        {64, -1, 1, MeshBuildSettingField::SrcLightmapIndex},
        {64, 0, -1, MeshBuildSettingField::DstLightmapIndex},
    };
    for (const Case& value : cases) {
        StaticMeshBuildInput input = InputFor(mesh);
        input.settings.minLightmapResolution = value.resolution;
        input.settings.srcLightmapIndex = value.source;
        input.settings.dstLightmapIndex = value.destination;
        StaticMeshBuildResult built(allocator);
        MeshDiagnostic failure;
        auto result = BuildStaticMeshLod(input, built, &failure);
        REQUIRE(!result);
        CHECK(result.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::InvalidSetting);
        CHECK(failure.issue == MeshIssue::InvalidLightmapSetting);
        CHECK(failure.index == static_cast<uint32>(value.field));

        input.settings.generateLightmapUVs = false;
        StaticMeshBuildResult unused(allocator);
        CHECK(BuildStaticMeshLod(input, unused));
    }

    // 경계 값은 된다.
    const int32 bounds[] = {3, 2048};
    for (int32 resolution : bounds) {
        StaticMeshBuildInput input = InputFor(mesh);
        input.settings.minLightmapResolution = resolution;
        StaticMeshBuildResult built(allocator);
        CHECK(BuildStaticMeshLod(input, built));
    }
}

// 보존 목록: 정적 빌드는 라이트맵 설정 넷을 소비하고(경고 없음), 스킨 빌드는 계속 보존한다.
TEST(StaticMeshLightmapUv_PreservedLists) {
    const MeshBuildSettingField fields[] = {
        MeshBuildSettingField::GenerateLightmapUVs, MeshBuildSettingField::MinLightmapResolution,
        MeshBuildSettingField::SrcLightmapIndex, MeshBuildSettingField::DstLightmapIndex};
    for (MeshBuildSettingField field : fields) {
        CHECK(!IsPreservedMeshBuildSetting(field));
        CHECK(IsPreservedSkinnedMeshBuildSetting(field));
    }

    SystemAllocator allocator;
    MeshSource mesh(allocator);
    REQUIRE(BuildCube(mesh, CubeSize));
    StaticMeshBuildInput input = InputFor(mesh);
    input.settings.minLightmapResolution = 128;
    input.settings.dstLightmapIndex = 2;
    StaticMeshBuildResult built(allocator);
    REQUIRE(BuildStaticMeshLod(input, built));
    CHECK(CountWarnings(built, AssetDiagnosticCode::UnsupportedSetting) == 0);
}

} // namespace static_mesh_lightmap_uv_tests_file
