#pragma once

#include <Base/Types.h>
#include <Graphics/DeviceMemoryCounter.h>

namespace rocks::graphics {

// 장치 자원 하나의 바이트를 DeviceMemoryCounter에 올려 두고, 사라질 때 내린다. backend의 자원
// 기록이 자원과 함께 갖고, 자원을 회수 대기로 넘길 때 함께 옮긴다. 그래서 만들다 실패한 길과 장치를
// 파괴하는 길에서도 따로 뺄 것이 없다. 이동만 된다.
//
// 사용 예:
//   record.counted = CountedDeviceMemory(memoryCounter_, bytes, desc.isStreamed);
//   // 놓을 때:
//   record.counted.BeginRetiring();
//   retired.counted = Move(record.counted);    // retired가 사라질 때 빠진다
//
// counter는 이 값보다 오래 살아야 한다(장치의 자원 표보다 먼저 선언한다).
class ROCKS_GRAPHICS_API CountedDeviceMemory {
public:
    CountedDeviceMemory() noexcept = default;
    CountedDeviceMemory(DeviceMemoryCounter& counter, uint64 bytes, bool isStreamed) noexcept;
    ~CountedDeviceMemory() noexcept;

    CountedDeviceMemory(CountedDeviceMemory&& other) noexcept;
    CountedDeviceMemory& operator=(CountedDeviceMemory&& other) noexcept;
    CountedDeviceMemory(const CountedDeviceMemory&) = delete;
    CountedDeviceMemory& operator=(const CountedDeviceMemory&) = delete;

    // 자원을 놓았고 fence를 기다린다. 두 번 불러도 한 번만 센다.
    void BeginRetiring() noexcept;

    // 세고 있는 바이트다. 빈 값이면 0이다.
    uint64 Bytes() const noexcept {
        return bytes_;
    }

private:
    void Release() noexcept;

    DeviceMemoryCounter* counter_ = nullptr;
    uint64 bytes_ = 0;
    bool isStreamed_ = false;
    bool isRetiring_ = false;
};

} // namespace rocks::graphics
