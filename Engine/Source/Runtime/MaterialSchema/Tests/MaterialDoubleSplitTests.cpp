#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/MaterialDoubleSplit.h>
#include <TestSupport/Test.h>

// Double 값(LWC) 나누기 시험이다(Docs/Design/MaterialSystem 6.9절, Ignis 14.9.7절 "해석기"): tile
// 경계(±1,048,576 cm — tile 크기의 반) 양쪽, 음수·0·큰 값, 그리고 tile × 크기 + offset이 원래 값과
// float 반올림 한 번 안에서 같음. 런타임 상수 프로그램·원문 생성기·Ignis 해석기가 이 함수 하나를
// 부르므로 세 곳이 같은 쪽을 고른다.
using namespace rocks;
using namespace rocks::material;
namespace material_double_split_tests_file {

namespace {

// tile 경계다(크기의 반).
constexpr double HalfTile = 1048576.0;

bool Same(MaterialDoubleParts parts, float tile, float offset) noexcept {
    return parts.tile == tile && parts.offset == offset;
}

} // namespace

TEST(MaterialDoubleSplit_TileBoundaries) {
    CHECK(MaterialDoubleTileSize == 2.0 * HalfTile);
    CHECK(Same(SplitMaterialDouble(0.0), 0.0f, 0.0f));
    CHECK(Same(SplitMaterialDouble(1.5), 0.0f, 1.5f));
    CHECK(Same(SplitMaterialDouble(-1.5), 0.0f, -1.5f));

    // +경계는 다음 tile로 올라간다(floor(½ + ½) = 1), −경계는 tile 0에 남는다(floor(−½ + ½) = 0).
    CHECK(Same(SplitMaterialDouble(HalfTile), 1.0f, -1048576.0f));
    CHECK(Same(SplitMaterialDouble(HalfTile - 0.25), 0.0f, 1048575.75f));
    CHECK(Same(SplitMaterialDouble(-HalfTile), 0.0f, -1048576.0f));
    CHECK(Same(SplitMaterialDouble(-HalfTile - 0.25), -1.0f, 1048575.75f));
    CHECK(Same(SplitMaterialDouble(3.0 * HalfTile), 2.0f, -1048576.0f));

    // 큰 값: offset은 |offset| ≤ 크기의 반이고 tile × 크기 + offset이 원래 값에 float 한 ulp
    // 안이다.
    const double samples[] = {123456789.125, -987654321.5, 1.0e12, -3.0e13,
                              2097152.0 * 1000.0 + 7.0};
    for (double value : samples) {
        const MaterialDoubleParts parts = SplitMaterialDouble(value);
        const double offset = static_cast<double>(parts.offset);
        CHECK(offset >= -HalfTile && offset <= HalfTile);
        const double rebuilt = static_cast<double>(parts.tile) * MaterialDoubleTileSize + offset;
        const double error = rebuilt > value ? rebuilt - value : value - rebuilt;
        CHECK(error <= 0.0625);
    }
}

} // namespace material_double_split_tests_file
