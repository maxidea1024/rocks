#pragma once

#include <Base/Types.h>
#include <Platform/Sync.h>

namespace rocks::graphics {

class PacedFrameGate;

// PacedFrameGate가 프레임마다 주는 표다. 렌더 packet에 실어 보낸다. 부수면 표를 돌려준다. 그래서
// 그리지 못하고 버린 프레임도 수가 맞는다. 표시 스레드에 넘길 때만 Detach한다.
class ROCKS_GRAPHICS_API PacedFrameTicket {
public:
    PacedFrameTicket() noexcept = default;
    ~PacedFrameTicket();

    PacedFrameTicket(PacedFrameTicket&& other) noexcept;
    PacedFrameTicket& operator=(PacedFrameTicket&& other) noexcept;
    PacedFrameTicket(const PacedFrameTicket&) = delete;
    PacedFrameTicket& operator=(const PacedFrameTicket&) = delete;

    bool IsValid() const noexcept {
        return gate_ != nullptr;
    }

    PacedFrameGate* Gate() const noexcept {
        return gate_;
    }

    // 표를 돌려줄 일을 부른 쪽이 맡는다(PacedPresentDesc::gate — 표시가 끝나면 장치가 Return을
    // 부른다). 빈 표면 null이다.
    PacedFrameGate* Detach() noexcept;

private:
    friend class PacedFrameGate;

    explicit PacedFrameTicket(PacedFrameGate& gate) noexcept : gate_(&gate) {
    }

    PacedFrameGate* gate_ = nullptr;
};

// 게임 프레임이 입력을 읽기 앞에서 표시를 기다리는 자리다(Docs/Design/Renderer 57.7절 FG4). 렌더
// lane의 Device::AcquirePacedFrame에서 기다리면 이미 읽은 입력이 그만큼 낡는다. 게임 lane은 장치를
// 만질 수 없으므로, 아직 화면에 나가지 않은 프레임의 수를 두 쪽이 함께 센다. 창마다 하나다.
//
// 사용 예(게임 lane):
//   while (!gate.Wait(10) && !tooLate) { window.PumpMessages(); }
//   ... 입력을 읽고 packet을 만든다 ...
//   packet.ticket = gate.Begin();
//
// 사용 예(렌더 lane):
//   PacedPresentDesc present;
//   present.gate = packet.ticket.Gate();
//   if (device.PresentPaced(swapChain, present)) { (void)packet.ticket.Detach(); }
//
// 스레드: 모든 함수를 어느 스레드에서나 부른다. 수명: 준 표가 모두 돌아온 뒤에 부순다(렌더 lane을
// 멈추고 스왑체인을 놓은 뒤).
class ROCKS_GRAPHICS_API PacedFrameGate {
public:
    // 표가 이만큼 나가 있어도 지나간다. 표시 텍스처 쌍이 둘이라 하나가 비어 있으면
    // AcquirePacedFrame이 기다리지 않는다.
    static constexpr uint32 AllowedFrames = 1;

    PacedFrameGate() noexcept = default;
    ~PacedFrameGate();

    PacedFrameGate(const PacedFrameGate&) = delete;
    PacedFrameGate& operator=(const PacedFrameGate&) = delete;

    // 나가 있는 표가 AllowedFrames개 이하가 될 때까지 기다린다. timeoutMs가 지나면 거짓이다. 창
    // 메시지를 처리하는 스레드는 짧게 나눠 부른다(표시가 창 메시지를 기다릴 수 있다).
    bool Wait(uint32 timeoutMs) noexcept;

    // 프레임 하나를 시작한다. 기다리지 않는다.
    PacedFrameTicket Begin() noexcept;

    // 표 하나를 돌려받는다. PacedFrameTicket의 소멸자와 표시 스레드가 부른다.
    void Return() noexcept;

    uint32 Outstanding() const noexcept;

private:
    mutable platform::Mutex mutex_;
    platform::ConditionVariable returned_;
    uint32 outstanding_ ROCKS_GUARDED_BY(mutex_) = 0;
};

} // namespace rocks::graphics
