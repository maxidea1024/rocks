#pragma once

#include <Base/Types.h>

namespace rocks::graphics {

// present마다의 번호와 입력 시각을 적어 두고, 화면에 나온 시각이 알려지면 짝지어 입력–화면 지연을
// 낸다(Docs/Design/Renderer 57.7절 FG4). 화면에 나온 시각은 몇 프레임 뒤에야 알려진다. 시계를 읽지
// 않으므로 시험이 시각을 준다.
//
// 사용 예:
//   swapChain->Present(...);
//   timeline.Presented(presentCount, inputTime);
//   if (화면에 나온 present의 번호와 시각을 안다) {
//       if (const uint64 delay = timeline.Displayed(number, displayTime)) { latest = delay; }
//   }
//
// 스레드: present를 부르는 스레드 하나가 쓴다.
class ROCKS_GRAPHICS_API PresentTimeline {
public:
    // 이보다 늦게 알려진 present는 짝을 찾지 못한다.
    static constexpr uint32 Capacity = 16;

    // number번 present가 inputTime(ns, 단조 시계)에 읽은 입력을 담았다. 입력 시각을 모르면
    // 0이다(생성 프레임).
    void Presented(uint32 number, uint64 inputTime) noexcept;

    // number번 present가 displayTime(ns, 단조 시계)에 화면에 나왔다. 입력을 읽고 나서 걸린 시간을
    // 돌려준다. 모르는 번호, 입력 시각이 없는 present, 이미 답한 번호는 0이다.
    uint64 Displayed(uint32 number, uint64 displayTime) noexcept;

    // 적어 둔 것을 비운다(스왑체인을 다시 만들면 번호가 처음부터 다시 간다).
    void Reset() noexcept;

private:
    struct Entry {
        uint32 number = 0;
        uint64 inputTime = 0;
    };

    // 칸은 번호 ÷ Capacity의 나머지다. 번호가 32 bit를 넘어 0으로 돌아가도 이어진다.
    Entry entries_[Capacity];
};

} // namespace rocks::graphics
