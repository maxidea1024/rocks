#include <Core/Containers/Span.h>
#include <Core/Text/NameOrder.h>
#include <TestSupport/Test.h>

// 이름 순서 시험이다(Docs/Design/Localization 5.11절 "이름 순서" — UE UE::ComparisonUtility).
namespace rocks {

namespace {

using NameCompare = int (*)(StringView, StringView) noexcept;

// names가 적힌 순서대로 엄격히 커지는가다(모든 쌍 — 추이성과 반대칭도 본다).
void ExpectNameOrder(NameCompare compare, Span<const StringView> names) noexcept {
    for (usize i = 0; i < names.Size(); ++i) {
        CHECK(compare(names[i], names[i]) == 0);
        for (usize j = i + 1; j < names.Size(); ++j) {
            CHECK(compare(names[i], names[j]) < 0);
            CHECK(compare(names[j], names[i]) > 0);
        }
    }
}

} // namespace

static_assert(CompareNamesByNumberSuffix("Cube2", "cube10") < 0);
static_assert(CompareNamesNaturally("Wall2_Left", "Wall10_Left") < 0);

// 끝의 숫자만 값이다: 숫자 없음, 작은 값 순. 가운데 숫자는 글자다. 20자리가 넘는 숫자도 값이다.
TEST(NameOrder_NumberSuffix) {
    const StringView names[] = {"",
                                "2",
                                "10",
                                "Chair",
                                "Cube",
                                "cube0",
                                "Cube2",
                                "cube10",
                                "Cube999999999",
                                "Cube10000000000",
                                "Cube99999999999999999999",
                                "Cube100000000000000000000",
                                "Cube10_a",
                                "Cube2_a",
                                "Cubes1"};
    ExpectNameOrder(&CompareNamesByNumberSuffix, names);
    CHECK(CompareNamesByNumberSuffix("Cube1", "cube001") == 0);
    CHECK(CompareNamesByNumberSuffix("Cube0", "Cube00") == 0);
    CHECK(CompareNamesByNumberSuffix("/game/a2/b2", "/game/a2/b10") < 0);
    CHECK(CompareNamesByNumberSuffix("\uAC002", "\uAC0010") < 0);
}

// 모든 숫자 묶음이 값이고 '_'는 건너뛴다. 끝까지 같으면 짧은 이름이 앞이다.
TEST(NameOrder_Natural) {
    const StringView names[] = {"",
                                "1",
                                "1a",
                                "2",
                                "10",
                                "Wall",
                                "Wall_",
                                "Wall1",
                                "Wall01",
                                "wall_2_Left",
                                "Wall2_Right",
                                "Wall3",
                                "Wall10_Left",
                                "Wall99999999999999999999",
                                "Wall100000000000000000000",
                                "Walls"};
    ExpectNameOrder(&CompareNamesNaturally, names);
    CHECK(CompareNamesNaturally("Ab", "aB") == 0);
    CHECK(CompareNamesNaturally("_a", "a_") == 0);
    // '_'로 나뉜 숫자는 두 묶음이다.
    CHECK(CompareNamesNaturally("A1_5", "A2") < 0);
    CHECK(CompareNamesNaturally("A1_5", "A15") < 0);
    CHECK(CompareNamesNaturally("\uAC002", "\uAC0010") < 0);
}

} // namespace rocks
