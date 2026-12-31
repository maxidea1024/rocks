#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 넘친 목록 때문에 다시 그릴 페이지를 정하는 규칙의 CPU 기준 구현이다(Docs/Design/VirtualShadows
// 9.6절). GPU의 것(VirtualShadowRedrawGpu)과 견주는 데만 쓴다.
//
// 사용 예(프레임마다):
//   redraw.Plan(frame, reset);
//   if (redraw.Redraws(page, drawnFrame)) { ... 그 층을 버린다 ... }
//   if (목록이 넘쳤다) { redraw.NoteOverflow(); }
class VirtualShadowRedrawReference {
public:
    // Shared/VirtualShadowPageLayout.h의 VirtualShadowRedraw… 자리와 이름이 같다.
    struct State {
        bool noted = false;
        uint32 frame = 0;
        uint32 first = 0;
        uint32 last = 0;
        bool again = false;
        uint32 next = 0;
        uint32 length = 0;
        uint32 left = 0;
        uint32 cursor = 0;
        uint32 start = 0;
        uint32 count = 0;
        uint32 ceiling = 0;
        bool grew = false;
    };

    // pageCount는 풀의 페이지 수(1 이상)다.
    ROCKS_RENDERER_API explicit VirtualShadowRedrawReference(uint32 pageCount) noexcept;

    // 프레임의 첫머리에 이번 창을 정한다. reset이면 페이지를 모두 버린 프레임이다.
    ROCKS_RENDERER_API void Plan(uint32 frame, bool reset) noexcept;

    // 이 프레임에 만든 목록이 넘쳤다. Plan 뒤에 부른다.
    void NoteOverflow() noexcept {
        state_.noted = true;
    }

    // page의 층을 drawnFrame에 마지막으로 그렸으면 이번에 버리는가다.
    ROCKS_RENDERER_API bool Redraws(uint32 page, uint32 drawnFrame) const noexcept;

    // 다시 그릴 것이 없고 넘친 목록도 없다.
    bool IsIdle() const noexcept {
        return state_.length == 0 && !state_.noted;
    }

    const State& Current() const noexcept {
        return state_;
    }

private:
    void Start() noexcept;
    void Resize() noexcept;
    void FinishRound() noexcept;

    uint32 pageCount_;
    State state_;
};

} // namespace rocks::render
