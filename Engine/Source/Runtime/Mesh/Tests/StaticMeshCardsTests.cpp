#include <Core/Memory/SystemAllocator.h>
#include <Mesh/StaticMesh/StaticMeshCardsValidation.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 정적 메시 카드의 축 표와 로드 검증 시험이다(Docs/Design/Renderer 37.5e절 3).
using namespace rocks;
namespace static_mesh_cards_tests_file {
namespace {

bool MakeCards(StaticMeshCards& cards) noexcept {
    cards.bounds = Box<double>(Vec3d(-10.0, -20.0, -30.0), Vec3d(10.0, 20.0, 30.0));
    const uint32 directions[] = {0, 3, 3, 5};
    for (const uint32 direction : directions) {
        StaticMeshCard card;
        card.halfExtent = Vec3(1.0f, 2.0f, 3.0f);
        card.direction = direction;
        if (!cards.cards.TryPushBack(card)) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(StaticMeshCards_AxesAreOrthonormal) {
    const Vec3 toward[] = {Vec3(-1.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                           Vec3(0.0f, -1.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f),
                           Vec3(0.0f, 0.0f, -1.0f), Vec3(0.0f, 0.0f, 1.0f)};
    for (uint32 direction = 0; direction < StaticMeshCardDirections; ++direction) {
        const StaticMeshCardAxes axes = StaticMeshCardAxesOf(direction);
        CHECK(axes.z == toward[direction]);
        CHECK(Dot(axes.x, axes.y) == 0.0f && Dot(axes.x, axes.z) == 0.0f &&
              Dot(axes.y, axes.z) == 0.0f);
        CHECK(Dot(axes.x, axes.x) == 1.0f && Dot(axes.y, axes.y) == 1.0f);
    }
}

TEST(StaticMeshCards_ValidationViolations) {
    SystemAllocator allocator;
    StaticMeshCards empty(allocator);
    CHECK(ValidateStaticMeshCards(empty));
    const struct {
        void (*change)(StaticMeshCards&) noexcept;
        uint32 index;
    } cases[] = {
        {[](StaticMeshCards& cards) noexcept { cards.bounds = Box<double>::Empty(); }, MeshNoIndex},
        {[](StaticMeshCards& cards) noexcept { cards.bounds.max.z = -30.0; }, MeshNoIndex},
        {[](StaticMeshCards& cards) noexcept { (void)cards.cards.TryResize(33); }, MeshNoIndex},
        {[](StaticMeshCards& cards) noexcept { cards.cards[3].direction = 6; }, 3},
        {[](StaticMeshCards& cards) noexcept { cards.cards[2].direction = 2; }, 2},
        {[](StaticMeshCards& cards) noexcept { cards.cards[1].halfExtent.y = 0.0f; }, 1},
        {[](StaticMeshCards& cards) noexcept {
             cards.cards[0].center.x = platform::PlatformMath::QuietNaN<float>();
         },
         0},
    };
    for (const auto& item : cases) {
        StaticMeshCards cards(allocator);
        REQUIRE(MakeCards(cards));
        REQUIRE(ValidateStaticMeshCards(cards));
        item.change(cards);
        MeshDiagnostic failure;
        auto checked = ValidateStaticMeshCards(cards, &failure);
        REQUIRE(!checked);
        CHECK(checked.Error() == ErrorCode::CorruptData);
        CHECK(failure.issue == MeshIssue::RenderCards && failure.index == item.index);
    }
}

} // namespace static_mesh_cards_tests_file
