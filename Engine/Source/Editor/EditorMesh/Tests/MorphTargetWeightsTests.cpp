#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Morphs/MorphTargetWeights.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 미리보기에 덮어쓴 morph 가중치 시험이다(Docs/Design/MeshEditor 17.10절 MX9f1 4).
namespace morph_target_weights_tests_file {

using namespace rocks;
using editor::MorphTargetWeights;

namespace {

Name Intern(NamePool& names, StringView text) noexcept {
    const auto name = names.TryIntern(text);
    return name ? name.Value() : Name{};
}

} // namespace

// 여럿에 쓰고 되돌린다. 0도 덮어쓴 값이고, 달라진 것이 없으면 거짓이다.
TEST(MorphTargetWeights_SetAndRemove) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    MorphTargetWeights weights(allocator);
    const Name both[] = {Intern(names, "Smile"), Intern(names, "Blink")};
    const Name smile = both[0];
    const Name blink = both[1];
    CHECK(!weights.Find(smile).HasValue());

    const auto set = weights.Set(both, 0.0f);
    CHECK(set && set.Value() && weights.View().Size() == 2u);
    CHECK(weights.Find(smile) == Optional<float>(0.0f));
    const auto again = weights.Set(both, 0.0f);
    CHECK(again && !again.Value());

    const auto one = weights.Set(Span<const Name>(&blink, 1), -0.5f);
    CHECK(one && one.Value() && weights.Find(blink) == Optional<float>(-0.5f) &&
          weights.Find(smile) == Optional<float>(0.0f));
    CHECK(weights.Remove(Span<const Name>(&smile, 1)) && !weights.Find(smile).HasValue());
    CHECK(!weights.Remove(Span<const Name>(&smile, 1)));
    CHECK(weights.View().Size() == 1u && weights.Find(blink) == Optional<float>(-0.5f));
}

// 할당에 실패하면 아무것도 쓰지 않는다.
TEST(MorphTargetWeights_OutOfMemoryChangesNothing) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    test::NFailAllocator failing(allocator);
    MorphTargetWeights weights(failing);
    const Name both[] = {Intern(names, "Smile"), Intern(names, "Blink")};
    failing.FailOnAttempt(1);
    CHECK(weights.Set(both, 1.0f).Error() == ErrorCode::OutOfMemory);
    CHECK(weights.View().IsEmpty());
}

} // namespace morph_target_weights_tests_file

#endif
