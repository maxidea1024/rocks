#include "ResidencyTestSupport.h"

#include <TextureStreaming/DeviceMemoryBudget.h>
#include <TextureStreaming/SaturatedMath.h>

using namespace rocks;
// 장치 메모리에서 쓸 몫을 구하는 시험이다(Docs/Design/TextureStreaming 5.10.1절).
namespace device_memory_budget_tests_file {

using namespace rocks::streaming;
using rocks::streaming::residency_test::Mebibyte;

namespace {

constexpr uint64 Step = DeviceMemoryBudget::StepBytes;

// 90%를 뺀 뒤가 mebibytes인 장치 메모리다.
constexpr uint64 BudgetFor(uint64 mebibytes) noexcept {
    return (mebibytes * Mebibyte * 10 + 8) / 9;
}

uint64 Once(const DeviceBudgetSettings& settings, uint64 budget, uint64 other = 0) noexcept {
    DeviceMemoryBudget value;
    return value.Update(settings, budget, other);
}

} // namespace

// 넘치면 형식의 가장 큰 값에서 멈춘다. 작은 형식도 int로 올라가 넘치지 않는다.
TEST(SaturatedMath_StopsAtTheLargestValue) {
    constexpr uint32 Largest = NumericLimits<uint32>::Max();
    constexpr uint64 Unlimited = NumericLimits<uint64>::Max();
    CHECK(AddSaturated(2u, 3u) == 5u);
    CHECK(AddSaturated(Largest - 1u, 1u) == Largest);
    CHECK(AddSaturated(Largest, 1u) == Largest);
    CHECK(AddSaturated(1u, Largest) == Largest);
    CHECK(AddSaturated(Unlimited, Unlimited) == Unlimited);
    CHECK(AddSaturated(uint64{Largest}, uint64{1}) == uint64{Largest} + 1);
    CHECK(AddSaturated(uint8{250}, uint8{10}) == uint8{255});
}

// 비율이 남기는 양과 상한 가운데 적게 남기는 쪽이다.
TEST(DeviceMemoryBudget_LeavesTheSmallerReserve) {
    DeviceBudgetSettings settings;
    settings.percent = 50;
    settings.reserveBytes = 1024 * Mebibyte;
    // 900 MiB의 절반은 450이고 16의 배수로 448이다. 1024를 남기면 0이므로 비율을 쓴다.
    CHECK(Once(settings, BudgetFor(900)) == 448 * Mebibyte);
    // 9000 MiB의 절반보다 1024만 남긴 7976이 크다. 16의 배수로 7968이다.
    CHECK(Once(settings, BudgetFor(9000)) == 7968 * Mebibyte);
    settings.reserveBytes = 0;
    CHECK(Once(settings, BudgetFor(9000)) == 8992 * Mebibyte);
    // 다른 것이 쓰는 몫을 뺀다. 모두 쓰면 0이다.
    CHECK(Once(settings, BudgetFor(9000), 1000 * Mebibyte) == 8000 * Mebibyte);
    CHECK(Once(settings, BudgetFor(9000), 20000 * Mebibyte) == 0);
}

// 장치를 보지 않거나 크기를 모르면 끝이 없다는 뜻의 값이다.
TEST(DeviceMemoryBudget_UnknownWithoutADevice) {
    DeviceBudgetSettings settings;
    CHECK(Once(settings, 0) == UnknownDeviceBytes);
    settings.percent = 0;
    CHECK(Once(settings, BudgetFor(9000)) == UnknownDeviceBytes);

    // 알다가 모르게 되고, 다시 알게 되면 바로 듣는다.
    DeviceMemoryBudget budget;
    settings.percent = 100;
    CHECK(budget.Update(settings, BudgetFor(160), 0) == 160 * Mebibyte);
    CHECK(budget.Update(settings, 0, 0) == UnknownDeviceBytes);
    CHECK(budget.Update(settings, BudgetFor(176), 0) == 176 * Mebibyte);
}

// 줄 때는 한 단위씩 바로, 늘 때는 두 단위가 모인 뒤에 바뀐다. 경계에서 오가지 않는다.
TEST(DeviceMemoryBudget_IgnoresSmallChanges) {
    DeviceBudgetSettings settings;
    settings.percent = 100;
    const uint64 device = BudgetFor(1600);
    const auto available = [&](DeviceMemoryBudget& budget, uint64 other) noexcept {
        return 1600 * Mebibyte - budget.Update(settings, device, other);
    };
    DeviceMemoryBudget budget;
    CHECK(available(budget, 10 * Step) == 10 * Step);
    CHECK(available(budget, 10 * Step + 64) == 11 * Step);
    CHECK(available(budget, 11 * Step) == 11 * Step);
    // 한 단위가 조금 못 되게, 그리고 한 단위보다 많이 돌아왔다.
    CHECK(available(budget, 10 * Step) == 11 * Step);
    CHECK(available(budget, 9 * Step + 64) == 11 * Step);
    CHECK(available(budget, 9 * Step) == 9 * Step);
    CHECK(available(budget, 5 * Step + 3) == 6 * Step);

    // 설정을 바꾸면 조금 는 것도 바로 듣는다.
    CHECK(available(budget, 5 * Step) == 6 * Step);
    settings.reserveBytes = 1;
    CHECK(available(budget, 5 * Step) == 5 * Step);
}

} // namespace device_memory_budget_tests_file
