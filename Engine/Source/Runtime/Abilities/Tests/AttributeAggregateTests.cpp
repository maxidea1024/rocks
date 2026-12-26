#include "../Private/AttributeAggregate.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 살아 있는 변경의 합산 시험이다(Docs/Design/Abilities 2.4절). 값은 이진수로 딱 떨어지게 골라
// 같은지 바로 본다.
namespace rocks::test {

namespace attribute_aggregate_tests_file {

namespace {

using detail::AttributeAggregate;

// 붙인 번호다. 실패하면 0이다.
uint64 Put(AttributeAggregate& aggregate, AttributeOp op, float magnitude, uint8 channel = 0,
           bool active = true) noexcept {
    auto added =
        aggregate.Add({.op = op, .channel = channel, .active = active, .magnitude = magnitude});
    CHECK(added);
    return added ? added.Value() : 0;
}

float All(const AttributeAggregate& aggregate, float base) noexcept {
    return aggregate.Evaluate(base, AttributeStackRule::All).value;
}

float Slowest(const AttributeAggregate& aggregate, float base) noexcept {
    return aggregate.Evaluate(base, AttributeStackRule::MostNegativeAndAllPositive).value;
}

} // namespace

// 값에 드는 변경만 안다. 하나를 뺀 값이 그대로면 들지 않은 것이다.
TEST(AttributeAggregate_KnowsWhatIsCounted) {
    SystemAllocator allocator;
    constexpr float Base = 100.0f;
    constexpr AttributeStackRule Every = AttributeStackRule::All;
    constexpr AttributeStackRule OneLoss = AttributeStackRule::MostNegativeAndAllPositive;
    {
        AttributeAggregate aggregate(allocator);
        const uint64 small = Put(aggregate, AttributeOp::Add, -10.0f);
        const uint64 off = Put(aggregate, AttributeOp::Add, -50.0f, 0, false);
        const uint64 large = Put(aggregate, AttributeOp::Multiply, 0.5f, 1);
        const uint64 gain = Put(aggregate, AttributeOp::Add, 5.0f);
        CHECK(aggregate.IsCounted(small, Base, Every) && aggregate.IsCounted(large, Base, Every));
        CHECK(aggregate.IsCounted(gain, Base, Every) && !aggregate.IsCounted(off, Base, Every));
        CHECK(!aggregate.IsCounted(small, Base, OneLoss) &&
              !aggregate.IsCounted(off, Base, OneLoss));
        CHECK(aggregate.IsCounted(large, Base, OneLoss) &&
              aggregate.IsCounted(gain, Base, OneLoss));
        CHECK(!aggregate.IsCounted(0, Base, Every) && !aggregate.IsCounted(gain + 1, Base, Every));
    }

    AttributeAggregate aggregate(allocator);
    const uint64 early = Put(aggregate, AttributeOp::Add, 5.0f);
    const uint64 beside = Put(aggregate, AttributeOp::Add, 5.0f, 1);
    const uint64 off = Put(aggregate, AttributeOp::Override, 1.0f, 2, false);
    const uint64 first = Put(aggregate, AttributeOp::Override, 40.0f, 1);
    const uint64 second = Put(aggregate, AttributeOp::Override, 70.0f, 1);
    const uint64 covered = Put(aggregate, AttributeOp::Override, 9.0f);
    const uint64 late = Put(aggregate, AttributeOp::Add, 2.0f, 3);
    CHECK(All(aggregate, Base) == 42.0f);
    CHECK(aggregate.IsCounted(first, Base, Every) && aggregate.IsCounted(late, Base, Every));
    for (const uint64 unused : {early, beside, off, second, covered}) {
        CHECK(!aggregate.IsCounted(unused, Base, Every));
    }
}

TEST(AttributeAggregate_OneChannel) {
    SystemAllocator allocator;
    AttributeAggregate aggregate(allocator);
    CHECK(aggregate.IsEmpty() && All(aggregate, 100.0f) == 100.0f);

    // (100 + 20) × (1 + 0.5 + 0.25) ÷ (1 + 1 + 2) × (1.5 × 2) + 3. 붙인 순서와 셈의 순서는 다르다.
    Put(aggregate, AttributeOp::AddFinal, 3.0f);
    Put(aggregate, AttributeOp::MultiplyCompound, 1.5f);
    Put(aggregate, AttributeOp::Divide, 2.0f);
    Put(aggregate, AttributeOp::Multiply, 1.5f);
    Put(aggregate, AttributeOp::Add, 30.0f);
    Put(aggregate, AttributeOp::Multiply, 1.25f);
    Put(aggregate, AttributeOp::Add, -10.0f);
    Put(aggregate, AttributeOp::MultiplyCompound, 2.0f);
    Put(aggregate, AttributeOp::Divide, 3.0f);
    CHECK(!aggregate.IsEmpty() && All(aggregate, 100.0f) == 160.5f);
}

// 앞 단계의 결과가 다음 단계의 바탕값이다. 빈 단계는 건너뛴다.
TEST(AttributeAggregate_Channels) {
    SystemAllocator allocator;
    AttributeAggregate aggregate(allocator);
    Put(aggregate, AttributeOp::Multiply, 2.0f, AttributeAggregate::ChannelCount - 1);
    Put(aggregate, AttributeOp::Add, 10.0f, AttributeAggregate::ChannelCount - 1);
    Put(aggregate, AttributeOp::Multiply, 1.5f, 0);
    CHECK(All(aggregate, 100.0f) == 320.0f);

    // 앞 단계를 바꾸는 Override 뒤에도 다음 단계는 센다.
    const uint64 replaced = Put(aggregate, AttributeOp::Override, 5.0f, 0);
    CHECK(All(aggregate, 100.0f) == 30.0f);
    CHECK(aggregate.Remove(replaced) && All(aggregate, 100.0f) == 320.0f);
}

// 먼저 붙은 Override가 듣는다. 꺼진 것은 듣지 않는다.
TEST(AttributeAggregate_Override) {
    SystemAllocator allocator;
    AttributeAggregate aggregate(allocator);
    const uint64 first = Put(aggregate, AttributeOp::Override, 7.0f);
    const uint64 second = Put(aggregate, AttributeOp::Override, 9.0f);
    Put(aggregate, AttributeOp::Add, 100.0f);
    Put(aggregate, AttributeOp::AddFinal, 100.0f);
    CHECK(All(aggregate, 1.0f) == 7.0f && Slowest(aggregate, 1.0f) == 7.0f);
    CHECK(aggregate.Update(first, 7.0f, false) && All(aggregate, 1.0f) == 9.0f);
    CHECK(aggregate.Update(first, 8.0f, true) && All(aggregate, 1.0f) == 8.0f);
    CHECK(aggregate.Remove(first) && All(aggregate, 1.0f) == 9.0f);
    CHECK(aggregate.Remove(second) && All(aggregate, 1.0f) == 201.0f);
}

TEST(AttributeAggregate_RemoveAndUpdate) {
    SystemAllocator allocator;
    AttributeAggregate aggregate(allocator);
    const uint64 first = Put(aggregate, AttributeOp::Add, 1.0f);
    const uint64 second = Put(aggregate, AttributeOp::Add, 2.0f);
    const uint64 off = Put(aggregate, AttributeOp::Add, 4.0f, 0, false);
    CHECK(first != 0 && second != 0 && first != second && All(aggregate, 0.0f) == 3.0f);

    CHECK(!aggregate.Update(first, 1.0f, true) && !aggregate.Update(off, 4.0f, false));
    // 꺼진 변경의 크기도 다른 효과가 읽는 값에 들 수 있으므로 바뀐 것이다.
    CHECK(aggregate.Update(off, 8.0f, false) && All(aggregate, 0.0f) == 3.0f);
    CHECK(aggregate.Update(off, 8.0f, true) && All(aggregate, 0.0f) == 11.0f);
    CHECK(aggregate.Update(second, 3.0f, true) && All(aggregate, 0.0f) == 12.0f);

    CHECK(aggregate.Remove(second) && !aggregate.Remove(second) && !aggregate.Remove(0));
    CHECK(!aggregate.Update(second, 9.0f, true) && All(aggregate, 0.0f) == 9.0f);

    // 뗀 번호를 다시 쓰지 않는다.
    const uint64 third = Put(aggregate, AttributeOp::Add, 5.0f);
    CHECK(third != second && third != off);
}

TEST(AttributeAggregate_InvalidContributions) {
    SystemAllocator inner;
    NFailAllocator allocator(inner);
    AttributeAggregate aggregate(allocator);
    CHECK(aggregate.Add({.channel = AttributeAggregate::ChannelCount}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(aggregate.Add({.magnitude = platform::PlatformMath::QuietNaN<float>()}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(aggregate.IsEmpty());

    allocator.FailOnAttempt(1);
    CHECK(aggregate.Add({.magnitude = 1.0f}).Error() == ErrorCode::OutOfMemory);
    CHECK(aggregate.IsEmpty());
}

TEST(AttributeAggregate_DivideByZero) {
    SystemAllocator allocator;
    AttributeAggregate aggregate(allocator);
    const uint64 half = Put(aggregate, AttributeOp::Divide, 0.5f);
    CHECK(All(aggregate, 100.0f) == 200.0f);
    Put(aggregate, AttributeOp::Divide, 0.5f);
    Put(aggregate, AttributeOp::Add, 1.0f);
    const auto evaluated = aggregate.Evaluate(100.0f, AttributeStackRule::All);
    CHECK(evaluated.dividedByZero && evaluated.value == 101.0f);
    CHECK(aggregate.Remove(half));
    CHECK(!aggregate.Evaluate(100.0f, AttributeStackRule::All).dividedByZero);
}

// 0.1과 0.9는 실수로 정확히 적지 못해 합이 0에 아주 가까운 수가 된다. 그것으로 나누지 않는다.
TEST(AttributeAggregate_DivideByAlmostZero) {
    SystemAllocator allocator;
    AttributeAggregate aggregate(allocator);
    Put(aggregate, AttributeOp::Divide, 0.1f);
    Put(aggregate, AttributeOp::Divide, 0.9f);
    const auto evaluated = aggregate.Evaluate(100.0f, AttributeStackRule::All);
    CHECK(evaluated.dividedByZero && evaluated.value == 100.0f);
}

// 줄이는 변경은 가장 많이 줄이는 하나만 센다.
TEST(AttributeAggregate_MostNegative) {
    SystemAllocator allocator;
    AttributeAggregate aggregate(allocator);
    CHECK(Slowest(aggregate, 600.0f) == 600.0f);
    Put(aggregate, AttributeOp::Multiply, 0.75f);
    const uint64 half = Put(aggregate, AttributeOp::Multiply, 0.5f);
    Put(aggregate, AttributeOp::Add, -50.0f);
    Put(aggregate, AttributeOp::Divide, 1.5f);
    Put(aggregate, AttributeOp::Multiply, 1.25f);
    // 600 × (1 − 0.5 + 0.25). 늘리는 변경은 모두 센다.
    CHECK(Slowest(aggregate, 600.0f) == 450.0f);

    // 가장 센 것이 꺼지면 다음으로 센 것(÷1.5)이 듣는다.
    CHECK(aggregate.Update(half, 0.5f, false));
    CHECK(Slowest(aggregate, 600.0f) == 500.0f);

    // 줄이는지는 바탕값에 따라 다르다. 바탕값이 작으면 빼기가 가장 세다.
    CHECK(Slowest(aggregate, 100.0f) == 62.5f);
}

// 값을 줄이는 Override도 가장 많이 줄일 때만 듣는다.
TEST(AttributeAggregate_MostNegativeOverride) {
    SystemAllocator allocator;
    AttributeAggregate aggregate(allocator);
    Put(aggregate, AttributeOp::Override, 300.0f);
    Put(aggregate, AttributeOp::Override, 100.0f);
    CHECK(All(aggregate, 600.0f) == 300.0f && Slowest(aggregate, 600.0f) == 100.0f);
    Put(aggregate, AttributeOp::Multiply, 0.0f);
    CHECK(All(aggregate, 600.0f) == 300.0f && Slowest(aggregate, 600.0f) == 0.0f);
}

// 다른 단계의 변경이어도 바탕값에 혼자 셈해 견준다. 음수 바탕값은 곱해서 커질 수 있다.
TEST(AttributeAggregate_MostNegativeAcrossChannels) {
    SystemAllocator allocator;
    AttributeAggregate aggregate(allocator);
    Put(aggregate, AttributeOp::Add, -10.0f, 0);
    Put(aggregate, AttributeOp::MultiplyCompound, 0.5f, 1);
    Put(aggregate, AttributeOp::Add, 4.0f, 2);
    CHECK(Slowest(aggregate, 100.0f) == 54.0f);
    // −100에는 ×0.5가 늘리는 변경이라 −10과 함께 듣는다.
    CHECK(Slowest(aggregate, -100.0f) == -51.0f);
}

TEST(AttributeOp_AppliesOnce) {
    using detail::ApplyAttributeOp;
    CHECK(ApplyAttributeOp(AttributeOp::Add, 10.0f, -4.0f) == 6.0f);
    CHECK(ApplyAttributeOp(AttributeOp::AddFinal, 10.0f, 4.0f) == 14.0f);
    CHECK(ApplyAttributeOp(AttributeOp::Multiply, 10.0f, 1.5f) == 15.0f);
    CHECK(ApplyAttributeOp(AttributeOp::MultiplyCompound, 10.0f, 0.5f) == 5.0f);
    CHECK(ApplyAttributeOp(AttributeOp::Divide, 10.0f, 4.0f) == 2.5f);
    CHECK(ApplyAttributeOp(AttributeOp::Divide, 10.0f, 0.0f) == 10.0f);
    CHECK(ApplyAttributeOp(AttributeOp::Divide, 10.0f, -1.0e-7f) == 10.0f);
    CHECK(ApplyAttributeOp(AttributeOp::Override, 10.0f, 3.0f) == 3.0f);
}

} // namespace attribute_aggregate_tests_file

} // namespace rocks::test
