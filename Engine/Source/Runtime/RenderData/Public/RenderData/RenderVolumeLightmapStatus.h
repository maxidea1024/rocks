#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Platform/Atomics.h>

namespace rocks::render {

// 렌더러가 받은 볼륨 라이트맵의 상태다.
enum class RenderVolumeLightmapState : uint8 {
    // 벽돌을 올리는 중이다.
    Uploading = 0,
    // 모두 올라가 켤 수 있다.
    Ready = 1,
    // 받지 않았다(이유는 Reason).
    Rejected = 2
};

// 볼륨 라이트맵 하나의 상태 칸이다(Docs/Design/Renderer 30.6.10절 — 결정 RL14). 렌더 lane이 쓰고
// 게임 lane이 읽는다. 게임 lane은 Ready를 본 뒤, 광원과 인스턴스를 바꾸는 packet에 켜기
// (RenderVolumeLightmapUse)를 함께 싣는다.
//
// 수명: 게임 lane이 만들고, 볼륨을 제거한 packet의 lane 마커가 도달할 때까지 놓지 않는다.
//
// 사용 예:
//   add.desc.status = &entry.status;
//   ... 다음 프레임들에서
//   if (entry.status.State() == render::RenderVolumeLightmapState::Ready) { ... 켠다 ... }
class RenderVolumeLightmapStatus {
public:
    RenderVolumeLightmapStatus() noexcept = default;

    RenderVolumeLightmapStatus(const RenderVolumeLightmapStatus&) = delete;
    RenderVolumeLightmapStatus& operator=(const RenderVolumeLightmapStatus&) = delete;

    // 아무 스레드에서 읽는다.
    RenderVolumeLightmapState State() const noexcept {
        return static_cast<RenderVolumeLightmapState>(
            value_.Load<platform::MemoryOrder::Acquire>() & StateMask);
    }

    // Rejected의 이유다. 그 밖의 상태에서는 None이다.
    ErrorCode Reason() const noexcept {
        return static_cast<ErrorCode>(value_.Load<platform::MemoryOrder::Acquire>() >> ReasonShift);
    }

    // 렌더 lane 전용이다.
    void PublishReady() noexcept {
        value_.Store<platform::MemoryOrder::Release>(
            static_cast<uint32>(RenderVolumeLightmapState::Ready));
    }

    // 렌더 lane 전용이다.
    void PublishRejected(ErrorCode reason) noexcept {
        value_.Store<platform::MemoryOrder::Release>(
            static_cast<uint32>(RenderVolumeLightmapState::Rejected) |
            (static_cast<uint32>(reason) << ReasonShift));
    }

private:
    static constexpr uint32 StateMask = 0xFF;
    static constexpr uint32 ReasonShift = 8;

    // 상태와 이유를 한 번에 게시한다(아래 8 bit가 상태).
    platform::Atomic<uint32> value_;
};

} // namespace rocks::render
