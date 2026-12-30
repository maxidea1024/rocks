#pragma once

#include <Base/NumericLimits.h>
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

// 스트리밍 텍스처가 쓸 수 있는 장치 메모리다. 둘을 더한 것이 전송하는 동안의 상한이다.
struct StreamingRoom {
    // 전송이 없을 때까지 쓸 바이트다.
    uint64 shareBytes = 0;
    // 전송하는 동안 새 텍스처와 옛 텍스처가 함께 있어 잠깐 더 쓰는 바이트다. 0보다 크다.
    uint64 temporaryBytes = 1;
};

// 장치가 텍스처를 만들지 못했을 때 실제 용량을 배운다(Docs/Design/TextureStreaming 5.10.5절).
// 예산은 우리가 센 값이라 조각난 자리나 다른 프로그램의 몫만큼 틀릴 수 있다.
//
//   DeviceMemoryPressure pressure;
//   // 전송을 시작할 때: generation = pressure.Generation();
//   // 장치 메모리가 모자라 실패하면: pressure.NoteFailure(그때 쓰던 바이트, generation);
//   // 프레임마다: if (pressure.Tick(상한, 임시 상한)) { 계획을 다시 계산한다. }
class ROCKS_TEXTURESTREAMING_API DeviceMemoryPressure {
public:
    // 낮춘 상한을 다시 올려 보기까지의 Tick 수다. 올린 뒤 바로 또 실패하면 두 배씩 늘린다.
    static constexpr uint32 MinWaitTicks = 600;
    static constexpr uint32 MaxWaitTicks = 4800;

    // 새 텍스처를 만들지 못했다. liveBytes는 그때 스트리밍 텍스처가 쓰던 바이트이고, 이것이 새
    // 상한이 된다. generation은 그 전송을 시작할 때의 Generation이다. 이미 낮춘 뒤에 옛 전송이 또
    // 실패한 것이면 더 낮추지 않는다: 낮출 때마다 쓰는 양이 줄어 필요한 것보다 훨씬 작아진다.
    // 낮췄으면 참이다.
    bool NoteFailure(uint64 liveBytes, uint32 generation) noexcept;

    // 프레임마다 부른다. room은 낮추지 않은 값이다. 한동안 실패가 없으면 상한을 조금 올리고, room의
    // 상한에 닿으면 없앤다. room에 끝이 없으면 배운 값의 두 배가 되었을 때 없앤다. 올렸거나
    // 없앴으면 참이다.
    bool Tick(const StreamingRoom& room) noexcept;

    // room을 배운 상한 안으로 줄인다.
    StreamingRoom Limit(const StreamingRoom& room) const noexcept;

    // 배운 상한이다. 없으면 가장 큰 값이다.
    uint64 CeilingBytes() const noexcept {
        return ceilingBytes_;
    }
    // 낮출 때마다 는다.
    uint32 Generation() const noexcept {
        return generation_;
    }

private:
    uint64 ceilingBytes_ = NumericLimits<uint64>::Max();
    // 마지막으로 낮췄을 때의 상한이다.
    uint64 learnedBytes_ = 0;
    uint32 generation_ = 0;
    uint32 waitTicks_ = MinWaitTicks;
    uint32 ticksLeft_ = 0;
    // 마지막으로 올린 뒤 지난 Tick 수다. 올린 적이 없으면 가장 큰 값이다.
    uint32 ticksSinceRaise_ = NumericLimits<uint32>::Max();
};

} // namespace rocks::streaming
