#include <AnimationRuntime/PoseChannels.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AR7c 시험이다(Docs/Design/AnimationRuntime 10.1절): 커브와 속성을 함께 옮기고 비우기.
namespace rocks::test {

TEST(PoseChannels_CopyAndClearBoth) {
    SystemAllocator system;
    NFailAllocator allocator(system);
    NamePool names(system);
    REQUIRE(names.Initialize(NamePoolConfig{}));
    const auto glow = names.TryIntern("Glow");
    const auto heat = names.TryIntern("Heat");
    REQUIRE(glow && heat);
    PoseChannels first(system);
    REQUIRE(first.curves.TrySet(glow.Value(), 2.0f) && first.attributes.TrySet(3, glow.Value(), 5));
    PoseChannels second(allocator);
    REQUIRE(second.curves.TrySet(heat.Value(), 1.0f) &&
            second.attributes.TrySet(1, heat.Value(), 1.0f) && second.TryAssign(first));
    CHECK(second.curves.Size() == 1 && second.curves.Get(glow.Value()) == 2.0f);
    REQUIRE(second.attributes.Size() == 1);
    CHECK(second.attributes.Values()[0].key.bone == 3 &&
          second.attributes.Values()[0].value.Get<int32>() == 5);
    REQUIRE(second.TryAssign(second));
    CHECK(second.curves.Size() == 1 && second.attributes.Size() == 1);

    // 어느 쪽의 할당이 실패해도 알린다.
    for (const uint32 attempt : {1u, 2u}) {
        PoseChannels fresh(allocator);
        allocator.FailOnAttempt(attempt);
        const auto copied = fresh.TryAssign(first);
        allocator.DisableFailure();
        CHECK(!copied && copied.Error() == ErrorCode::OutOfMemory);
    }

    second.Clear();
    CHECK(second.curves.Size() == 0 && second.attributes.IsEmpty());
}

} // namespace rocks::test
