#include <Base/Types.h>
#include <Core/Hash/Fnv1a.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 32·64비트 FNV-1a 알려진 값(FNV 참조 구현 시험 벡터)이다.
namespace {

constexpr uint32 Fnv1aEmpty = 0x811c9dc5u;
constexpr uint32 Fnv1aLetterA = 0xe40c292cu;
constexpr uint32 Fnv1aFoobar = 0xbf9cf968u;

static_assert(Fnv1a32("") == Fnv1aEmpty);
static_assert(Fnv1a32("a") == Fnv1aLetterA);
static_assert(Fnv1a32("foobar") == Fnv1aFoobar);

constexpr uint64 Fnv1a64Empty = 0xcbf29ce484222325ull;
constexpr uint64 Fnv1a64LetterA = 0xaf63dc4c8601ec8cull;
constexpr uint64 Fnv1a64Foobar = 0x85944171f73967e8ull;

static_assert(Fnv1a64("") == Fnv1a64Empty);
static_assert(Fnv1a64("a") == Fnv1a64LetterA);
static_assert(Fnv1a64("foobar") == Fnv1a64Foobar);

struct Fnv1aVector {
    StringView text;
    uint32 hash;
};

constexpr Fnv1aVector Fnv1aVectors[] = {
    {"", Fnv1aEmpty}, {"a", Fnv1aLetterA}, {"foobar", Fnv1aFoobar}};

struct Fnv1a64Vector {
    StringView text;
    uint64 hash;
};

constexpr Fnv1a64Vector Fnv1a64Vectors[] = {
    {"", Fnv1a64Empty}, {"a", Fnv1a64LetterA}, {"foobar", Fnv1a64Foobar}};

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

TEST(Fnv1a64_KnownVectors) {
    for (const Fnv1a64Vector& vector : Fnv1a64Vectors) {
        StringView text = vector.text;
        CHECK(Fnv1a64(text) == vector.hash);
    }

    // 0 byte도 입력이다(이진 byte 줄).
    constexpr char zero[] = {'\0'};
    CHECK(Fnv1a64(StringView(zero, 1)) != Fnv1a64Empty);
}
