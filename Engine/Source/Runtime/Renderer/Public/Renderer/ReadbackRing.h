#pragma once

#include <Base/Types.h>
#include <Graphics/DeviceTypes.h>

namespace rocks::render {

// readback 고리의 칸 수다(UE FEyeAdaptationManager MAX_READBACK_BUFFERS).
inline constexpr uint32 ReadbackRingSize = 4;

// 프레임마다 하나씩 요청하고 몇 프레임 뒤 회수하는 장치 readback의 고리다(Docs/Design/Renderer
// 51.4.1·53.4절 — UE ExposureReadbackBuffers·WriteIndex·NumPending). 노출과 light grid 진단이
// 쓴다. handle만 갖는다 — 놓기(Device::ReleaseReadback)는 쓰는 쪽 몫이다.
//
// 사용 예:
//   if (!ring.Full()) ring.Push(request.handle);          // 그래프 기록 전
//   while (ring.pending > 0 && ready(ring.Oldest())) {    // 다음 프레임들
//       device.ReleaseReadback(ring.Oldest());
//       ring.PopOldest();
//   }
struct ReadbackRing {
    graphics::ReadbackHandle slots[ReadbackRingSize]{};
    uint32 writeIndex = 0;
    uint32 pending = 0;

    bool Full() const noexcept {
        return pending >= ReadbackRingSize;
    }

    // 가장 오래된 대기 칸이다(pending > 0일 때).
    graphics::ReadbackHandle Oldest() const noexcept {
        return slots[(writeIndex + ReadbackRingSize - pending) % ReadbackRingSize];
    }

    void PopOldest() noexcept {
        slots[(writeIndex + ReadbackRingSize - pending) % ReadbackRingSize] = {};
        --pending;
    }

    // 새 요청을 넣는다(Full이 아닐 때).
    void Push(graphics::ReadbackHandle handle) noexcept {
        slots[writeIndex] = handle;
        writeIndex = (writeIndex + 1) % ReadbackRingSize;
        ++pending;
    }
};

// 판의 크기가 프레임마다 다를 수 있는 readback의 고리다.
struct SizedReadbackRing {
    ReadbackRing ring;
    usize bytes[ReadbackRingSize] = {};
    // 읽기나 요청이 실패했다고 알렸는가(한 번)다.
    bool failureReported = false;

    usize OldestBytes() const noexcept {
        return bytes[(ring.writeIndex + ReadbackRingSize - ring.pending) % ReadbackRingSize];
    }

    void Push(graphics::ReadbackHandle handle, usize size) noexcept {
        bytes[ring.writeIndex] = size;
        ring.Push(handle);
    }
};

} // namespace rocks::render
