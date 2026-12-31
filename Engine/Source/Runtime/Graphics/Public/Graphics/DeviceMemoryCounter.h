#pragma once

#include <Base/Types.h>
#include <Graphics/DeviceTypes.h>

namespace rocks::graphics {

// 장치가 만들어 아직 해제하지 않은 자원의 바이트를 센다(Docs/Design/TextureStreaming 5.10.1절).
// backend가 하나씩 갖고, 더하고 빼는 일은 자원 기록이 가진 CountedDeviceMemory가 한다. 직접 부르지
// 않는다. 스레드 안전.
//
// 스트리밍 텍스처와 그 밖의 것을 처음부터 따로 센다. 전체에서 스트리밍을 빼서 구하면, 두 값을 읽는
// 사이에 텍스처가 생길 때 뺀 값이 틀린다.
class ROCKS_GRAPHICS_API DeviceMemoryCounter {
public:
    DeviceMemoryCounter() noexcept = default;

    DeviceMemoryCounter(const DeviceMemoryCounter&) = delete;
    DeviceMemoryCounter& operator=(const DeviceMemoryCounter&) = delete;

    // 자원 하나를 만들었다. 그 자원을 다른 스레드에 알리기 전에 부른다.
    void Add(uint64 bytes, bool isStreamed) noexcept;

    // 스트리밍 텍스처를 놓았다. 메모리는 fence가 끝날 때까지 남는다.
    void BeginRetiring(uint64 bytes) noexcept;

    // 자원을 해제했다. isRetiring은 BeginRetiring을 부른 것인가다.
    void Remove(uint64 bytes, bool isStreamed, bool isRetiring) noexcept;

    DeviceMemoryUsage Usage() const noexcept;

private:
    // 원자 접근만 한다.
    uint64 streamedBytes_ = 0;
    uint64 retiringBytes_ = 0;
    uint64 otherBytes_ = 0;
};

} // namespace rocks::graphics
