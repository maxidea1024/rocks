#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <TextureStreaming/DeviceMemoryBudget.h>

namespace rocks::streaming {

namespace {

constexpr uint64 SubtractToZero(uint64 value, uint64 amount) noexcept {
    return value > amount ? value - amount : 0;
}

} // namespace

uint64 DeviceMemoryBudget::Update(const DeviceBudgetSettings& settings, uint64 budgetBytes,
                                  uint64 otherBytes) noexcept {
    const bool settingsChanged = !(settings == settings_);
    settings_ = settings;
    if (settings.percent == 0 || budgetBytes == 0) {
        bytes_ = UnknownDeviceBytes;
        return bytes_;
    }

    // 10%는 조각나서 쓰지 못하는 자리로 본다.
    const uint64 total = budgetBytes - budgetBytes / 10;
    const uint64 reserve = total / 100 * (100 - settings.percent);
    const uint64 usable = total - math::Min(reserve, settings.reserveBytes);
    const uint64 available = SubtractToZero(usable, otherBytes);
    const uint64 stepped = available / StepBytes * StepBytes;
    if (settingsChanged || bytes_ == UnknownDeviceBytes || stepped < bytes_ ||
        available - bytes_ >= 2 * StepBytes) {
        bytes_ = stepped;
    }

    return bytes_;
}

uint64 StreamingShare(const ResidencySettings& settings, uint64 nonStreamingBytes,
                      uint64 deviceBytes) noexcept {
    const uint64 pool = settings.poolBytes;
    const uint64 margin = settings.marginBytes;
    const uint64 available = SubtractToZero(SubtractToZero(pool, nonStreamingBytes), margin);
    if (deviceBytes == UnknownDeviceBytes || pool == NumericLimits<uint64>::Max()) {
        return available;
    }

    // 장치에 자리가 넉넉하면 비스트리밍의 몫을 풀에서 빼지 않는다. 풀이 작은 등급에서 비스트리밍이
    // 풀을 다 차지하는 일을 막는다(UE와 같다).
    const uint64 device = math::Min(SubtractToZero(deviceBytes, margin), pool);
    return settings.limitToDevice || device > available ? device : available;
}

} // namespace rocks::streaming
