#pragma once

#include <Base/Types.h>
#include <TextureStreaming/ResidencyTypes.h>

namespace rocks::streaming {

// 장치 메모리 가운데 얼마를 쓸지다(Docs/Design/TextureStreaming 5.10.1절). 기본값은 UE와 같다.
struct DeviceBudgetSettings {
    // 장치 메모리의 몇 %까지 쓸지다. 0이면 장치를 보지 않는다. 100 이하다.
    uint32 percent = 70;
    // 위의 비율이 남기는 양의 상한이다. 메모리가 많은 장치에서 비율만으로 너무 많이 남기지 않게
    // 한다.
    uint64 reserveBytes = 1024ull * 1024 * 1024;

    friend constexpr bool operator==(const DeviceBudgetSettings&,
                                     const DeviceBudgetSettings&) noexcept = default;
};

// 스트리밍 텍스처가 쓸 수 있는 장치 메모리를 구한다. 버퍼 하나만 만들어도 바뀌는 값을 그대로 쓰면
// 상주 계획이 쉬지 못하므로, StepBytes 단위로 내리고 조금 는 것은 넘긴다.
//
//   DeviceMemoryBudget budget;
//   // 프레임마다:
//   input.deviceBytes = budget.Update(settings, device.QueryMemoryBudget(),
//                                     device.QueryMemoryUsage().otherBytes);
class ROCKS_TEXTURESTREAMING_API DeviceMemoryBudget {
public:
    static constexpr uint64 StepBytes = 16ull * 1024 * 1024;

    // budgetBytes는 운영체제가 준 장치 메모리이고 0이면 모르는 것이다. otherBytes는 스트리밍 텍스처
    // 말고 쓰고 있는 양이다. 줄어든 것은 바로 듣고, 는 것은 한 단위를 넘게 더 늘어야 듣는다. 설정이
    // 바뀌면 바로 새로 정한다. 장치를 보지 않거나 모르면 UnknownDeviceBytes다.
    uint64 Update(const DeviceBudgetSettings& settings, uint64 budgetBytes,
                  uint64 otherBytes) noexcept;

private:
    DeviceBudgetSettings settings_;
    uint64 bytes_ = UnknownDeviceBytes;
};

// 풀과 장치 메모리 가운데 스트리밍 텍스처가 쓸 수 있는 바이트다(5.10.1절의 share). 고정분을 빼기
// 전의 값이다. nonStreamingBytes는 스트리밍하지 않는 텍스처의 바이트이고, deviceBytes는
// DeviceMemoryBudget::Update의 값이다.
ROCKS_TEXTURESTREAMING_API uint64 StreamingShare(const ResidencySettings& settings,
                                                 uint64 nonStreamingBytes,
                                                 uint64 deviceBytes) noexcept;

} // namespace rocks::streaming
