#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/StaticMesh/StaticMeshCards.h>
#include <RenderData/RenderMeshCards.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Meshes/MeshCardsRenderDesc.h>

// 쿠킹 카드 → 렌더 기술 시험이다(Docs/Design/Renderer 37.5f절 3.1).
using namespace rocks;

namespace mesh_cards_render_desc_tests_file {

// 두 층이 같은 방향 번호와 축을 쓴다.
TEST(MeshCardsRenderDesc_AxesMatchTheCookedCards) {
    const Vec3 unit[] = {Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f)};
    for (uint32 direction = 0; direction < StaticMeshCardDirections; ++direction) {
        const StaticMeshCardAxes cooked = StaticMeshCardAxesOf(direction);
        const render::RenderMeshCardAxes axes = render::RenderMeshCardAxesOf(direction);
        CHECK(cooked.x == unit[axes.x] && cooked.y == unit[axes.y]);
        CHECK(cooked.z == ((direction & 1u) != 0 ? unit[axes.z] : -unit[axes.z]));
    }
}

TEST(MeshCardsRenderDesc_CopiesAndRejects) {
    SystemAllocator allocator;
    StaticMeshCards source(allocator);
    MeshCardsRenderStorage storage(allocator);
    CHECK(MakeMeshCardsRenderDesc(source, storage).Error() == ErrorCode::InvalidArgument);
    source.bounds.min = Vec3d(-1.0, -2.0, -3.0);
    source.bounds.max = Vec3d(4.0, 5.0, 6.0);
    StaticMeshCard card;
    card.halfExtent = Vec3(1.0f, 2.0f, 3.0f);
    for (uint32 direction = 0; direction < StaticMeshCardDirections; ++direction) {
        card.direction = direction;
        card.center.x = static_cast<float>(direction);
        REQUIRE(source.cards.TryPushBack(card));
    }

    // 다시 써도 이전 카드가 남지 않는다.
    REQUIRE(MakeMeshCardsRenderDesc(source, storage));
    REQUIRE(MakeMeshCardsRenderDesc(source, storage));
    REQUIRE(storage.desc.cards.Size() == StaticMeshCardDirections);
    CHECK(storage.desc.boundsMin == Vec3(-1.0f, -2.0f, -3.0f) &&
          storage.desc.boundsMax == Vec3(4.0f, 5.0f, 6.0f) && !storage.desc.mostlyTwoSided);
    CHECK(storage.desc.cards[4].direction == 4 && storage.desc.cards[4].center.x == 4.0f &&
          storage.desc.cards[4].halfExtent == card.halfExtent);

    source.cards[2].halfExtent.y = 0.0f;
    CHECK(MakeMeshCardsRenderDesc(source, storage).Error() == ErrorCode::CorruptData);
    source.cards[2] = card;
    while (source.cards.Size() <= StaticMeshMaxCards) {
        REQUIRE(source.cards.TryPushBack(card));
    }

    CHECK(MakeMeshCardsRenderDesc(source, storage).Error() == ErrorCode::CorruptData);
}

} // namespace mesh_cards_render_desc_tests_file
