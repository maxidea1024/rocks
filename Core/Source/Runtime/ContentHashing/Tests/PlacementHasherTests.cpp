#include <ContentHashing/PlacementHasher.h>
#include <Core/Math/Transform.h>
#include <TestSupport/Test.h>

// 놓은 자리의 목록 해시 시험이다(Docs/Design/Ignis 14.8.12절): 수·순서·값·앞에 둔 해시가 다르면
// 다르고, 부호만 다른 0은 같으며, 모았다 해시하는 경계를 넘어도 이어진다.
using namespace rocks;

namespace placement_hasher_tests_file {

namespace {

// 한꺼번에 해시하는 수(200)를 여러 번 넘는다.
constexpr uint32 ManyPlacements = 1001;

Transform PlacedAt(double x) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, 2.0, 3.0), Vec3d::One());
}

// 0부터 count까지 놓은 해시다. moved번은 1 cm 옮긴다.
ContentHash HashRow(uint32 count, uint32 moved) noexcept {
    PlacementHasher hasher;
    for (uint32 index = 0; index < count; ++index) {
        hasher.Add(PlacedAt(static_cast<double>(index) * 100.0 + (index == moved ? 1.0 : 0.0)));
    }

    return hasher.Finish();
}

} // namespace

TEST(PlacementHasher_CountOrderAndValuesMatter) {
    const auto pair = [](const Transform& first, const Transform& second) noexcept {
        PlacementHasher hasher;
        hasher.Add(first);
        hasher.Add(second);
        return hasher.Finish();
    };
    const ContentHash base = pair(PlacedAt(1.0), PlacedAt(5.0));
    CHECK(pair(PlacedAt(1.0), PlacedAt(5.0)) == base);
    CHECK(pair(PlacedAt(5.0), PlacedAt(1.0)) != base);

    Transform turned = PlacedAt(5.0);
    turned.rotation = Quatd(0.0, 0.0, 1.0, 0.0);
    CHECK(pair(PlacedAt(1.0), turned) != base);
    Transform grown = PlacedAt(5.0);
    grown.scale.z = 1.5;
    CHECK(pair(PlacedAt(1.0), grown) != base);

    PlacementHasher one;
    one.Add(PlacedAt(1.0));
    CHECK(one.Finish() != base);
    CHECK(PlacementHasher().Finish() != PlacementHasher(base).Finish());
}

TEST(PlacementHasher_SignOfZeroDoesNotMatter) {
    PlacementHasher positive;
    positive.Add(PlacedAt(0.0));
    PlacementHasher negative;
    negative.Add(PlacedAt(-0.0));
    CHECK(positive.Finish() == negative.Finish());
}

TEST(PlacementHasher_LongListsKeepEveryPlacement) {
    const ContentHash base = HashRow(ManyPlacements, ManyPlacements);
    const uint32 moved[] = {0, 199, 200, ManyPlacements - 1};
    for (const uint32 index : moved) {
        CHECK(HashRow(ManyPlacements, index) != base);
    }

    CHECK(HashRow(ManyPlacements - 1, ManyPlacements) != base);
    CHECK(HashRow(ManyPlacements, ManyPlacements) == base);
}

} // namespace placement_hasher_tests_file
