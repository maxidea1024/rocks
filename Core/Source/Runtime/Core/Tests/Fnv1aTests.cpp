#include <Base/Types.h>
#include <Core/Hash/Fnv1a.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 32비트 FNV-1a 알려진 값(FNV 참조 구현 시험 벡터)이다.
namespace {

constexpr uint32 Fnv1aEmpty = 0x811c9dc5u;
constexpr uint32 Fnv1aLetterA = 0xe40c292cu;
constexpr uint32 Fnv1aFoobar = 0xbf9cf968u;

static_assert(Fnv1a32("") == Fnv1aEmpty);
static_assert(Fnv1a32("a") == Fnv1aLetterA);
static_assert(Fnv1a32("foobar") == Fnv1aFoobar);

struct Fnv1aVector {
    StringView text;
    uint32 hash;
};

constexpr Fnv1aVector Fnv1aVectors[] = {
    {"", Fnv1aEmpty}, {"a", Fnv1aLetterA}, {"foobar", Fnv1aFoobar}};

} // namespace

TEST(Fnv1a_KnownVectors) {
    // 런타임 값도 컴파일 타임 값과 같다.
    for (const Fnv1aVector& vector : Fnv1aVectors) {
        StringView text = vector.text;
        CHECK(Fnv1a32(text) == vector.hash);
    }

    // 대소문자를 구분한다.
    CHECK(Fnv1a32("A") != Fnv1aLetterA);
}
