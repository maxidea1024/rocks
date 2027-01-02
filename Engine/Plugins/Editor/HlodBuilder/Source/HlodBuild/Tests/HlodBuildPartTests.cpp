#include <Core/Memory/SystemAllocator.h>
#include <HlodBuild/HlodBuildPart.h>
#include <TestSupport/Test.h>

// 소스를 빌더마다 나누는 시험이다(Docs/Design/Hlod 4.1절 "나누기").
using namespace rocks;
namespace hlod_build_part_tests_file {

namespace {

bool Add(Array<HlodSource>& sources, uint64 actor, HlodBatching batching, StringView builder,
         bool hasMesh = true) noexcept {
    HlodSource source(sources.GetAllocator());
    source.actor = Guid{1, actor};
    source.batching = batching;
    source.mesh = hasMesh ? AssetId{Guid{2, 1}} : AssetId{};
    return source.builder.TryAssign(builder) && sources.TryPushBack(Move(source));
}

} // namespace

TEST(HlodBuildPart_BatchingThenOwnThenLayer) {
    SystemAllocator allocator;
    Array<HlodSource> sources(allocator);
    REQUIRE(Add(sources, 1, HlodBatching::None, ""));
    REQUIRE(Add(sources, 2, HlodBatching::Instances, "Terrain"));
    REQUIRE(Add(sources, 3, HlodBatching::MeshSections, ""));
    REQUIRE(Add(sources, 4, HlodBatching::None, "Terrain"));
    REQUIRE(Add(sources, 5, HlodBatching::None, HlodMergeBuilderName));
    REQUIRE(Add(sources, 6, HlodBatching::None, ""));
    // 메시가 없으면 hlodBatching을 따를 수 없다.
    REQUIRE(Add(sources, 7, HlodBatching::Instances, "Terrain", false));

    Array<HlodBuildPart> parts(allocator);
    REQUIRE(SplitHlodSources(allocator, HlodWrapBuilderName, sources, parts));
    CHECK(sources.IsEmpty());
    REQUIRE(parts.Size() == 5);

    CHECK(parts[0].builder.View() == HlodWrapBuilderName);
    REQUIRE(parts[0].sources.Size() == 2);
    CHECK(parts[0].sources[0].actor.low == 1 && parts[0].sources[1].actor.low == 6);
    CHECK(parts[1].builder.View() == HlodInstancesBuilderName);
    CHECK(parts[1].sources.Size() == 1 && parts[1].sources[0].actor.low == 2);
    // 머티리얼을 남기고 합칠 것과 층처럼 합칠 것은 섞지 않는다.
    CHECK(parts[2].builder.View() == HlodMergeBuilderName && parts[2].keepsMaterials);
    CHECK(parts[3].builder.View() == "Terrain" && parts[3].sources.Size() == 2);
    CHECK(parts[4].builder.View() == HlodMergeBuilderName && !parts[4].keepsMaterials);
}

TEST(HlodBuildPart_LayerKindsNameTheirBuilder) {
    CHECK(HlodLayerBuilderName(HlodLayerKind::Instances, "Mine") == HlodInstancesBuilderName);
    CHECK(HlodLayerBuilderName(HlodLayerKind::Merge, "Mine") == HlodMergeBuilderName);
    CHECK(HlodLayerBuilderName(HlodLayerKind::Simplify, "Mine") == HlodSimplifyBuilderName);
    CHECK(HlodLayerBuilderName(HlodLayerKind::Wrap, "Mine") == HlodWrapBuilderName);
    CHECK(HlodLayerBuilderName(HlodLayerKind::Custom, "Mine") == "Mine");
}

} // namespace hlod_build_part_tests_file
