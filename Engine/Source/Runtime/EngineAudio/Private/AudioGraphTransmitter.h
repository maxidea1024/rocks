#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <SoundGraph/SoundGraphServices.h>

// 장치 하나의 SoundGraph Send·Receive 채널 표다(Docs/Design/AudioSystem 3.57.44절 f7b). (이름,
// 형식)마다 채널 하나를 참조 계수로 나누고, 마지막이 놓이면 비워 다시 쓴다. 장치 제어 쪽이
// SharedPtr로 쥐고 그래프 clip 칸 서비스에 넣는다(인스턴스도 SharedPtr로 쥐어 표가 인스턴스보다
// 오래 산다).
//
// 스레드: Acquire·Release·Rejected는 제어 쪽 하나(인스턴스 생성·소멸)다. 채널 값은 AudioRT가 원자로
// 쓰고 읽는다.
namespace rocks {

// 장치마다 Send·Receive 채널 수다.
inline constexpr uint32 MaxGraphTransmitChannels = 256;

class ROCKS_ENGINEAUDIO_API GraphTransmitTable final : public soundgraph::SoundGraphTransmitter {
public:
    explicit GraphTransmitTable(Allocator& allocator) noexcept;

    // 채널 칸을 잡는다(Initialize — 할당). 오류: 할당 실패.
    Result<void> Initialize() noexcept;

    Result<soundgraph::SoundGraphTransmitChannel*>
    Acquire(StringView address, soundgraph::SoundPinType type) noexcept override;
    void Release(soundgraph::SoundGraphTransmitChannel* channel) noexcept override;

    // 표가 가득 차 거절한 수(누계 — graphTransmitRejected)다.
    uint64 Rejected() const noexcept {
        return rejected_;
    }

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        soundgraph::SoundPinType type = soundgraph::SoundPinType::Float;
        uint32 refs = 0;
        soundgraph::SoundGraphTransmitChannel channel;
    };

    Allocator& allocator_;
    // 크기는 Initialize에서 정하고 바꾸지 않는다(채널 주소가 움직이지 않는다).
    Array<Entry> entries_;
    uint64 rejected_ = 0;
};

} // namespace rocks
