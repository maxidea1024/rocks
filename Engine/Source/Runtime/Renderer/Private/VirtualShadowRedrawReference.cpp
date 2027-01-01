#include <Renderer/VirtualShadowRedrawReference.h>

#include <Core/Math/MathUtility.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace rocks::render {

VirtualShadowRedrawReference::VirtualShadowRedrawReference(uint32 pageCount) noexcept
    : pageCount_(pageCount) {
}

// 쉬다가 넘쳤다. 바로 앞 프레임에 그린 것을 한 바퀴 돌며 버린다.
void VirtualShadowRedrawReference::Start() noexcept {
    state_.first = state_.frame;
    state_.last = state_.frame;
    state_.again = false;
    state_.length = virtual_shadow_layout::VirtualShadowRedrawMaxPages;
    state_.left = pageCount_;
    state_.ceiling = virtual_shadow_layout::VirtualShadowRedrawMaxPages;
    state_.grew = false;
}

void VirtualShadowRedrawReference::Resize() noexcept {
    if (!state_.noted) {
        const uint32 before = state_.length;
        state_.length = math::Min(before * 2, state_.ceiling);
        state_.grew = state_.length > before;
        return;
    }

    // 버리는 프레임에 또 넘쳤다. 그때 그린 것은 다음 바퀴가 버린다.
    if (!state_.again) {
        state_.again = true;
        state_.next = state_.frame;
    }

    state_.last = state_.frame;
    state_.length =
        math::Max(state_.length / 2, uint32{virtual_shadow_layout::VirtualShadowRedrawMinPages});
    if (state_.grew) {
        state_.ceiling = state_.length;
        state_.grew = false;
    }
}

void VirtualShadowRedrawReference::FinishRound() noexcept {
    state_.first = state_.next;
    if (state_.again) {
        state_.left = pageCount_;
        state_.again = false;
    } else {
        state_.length = 0;
    }
}

void VirtualShadowRedrawReference::Plan(uint32 frame, bool reset) noexcept {
    if (reset) {
        state_ = State{};
        state_.ceiling = virtual_shadow_layout::VirtualShadowRedrawMaxPages;
    } else if (state_.length != 0) {
        Resize();
        if (state_.left == 0) {
            FinishRound();
        }
    } else if (state_.noted) {
        Start();
    }

    state_.noted = false;
    state_.frame = frame;
    state_.start = state_.cursor;
    state_.count = math::Min(state_.length, state_.left);
    state_.left -= state_.count;
    state_.cursor = (state_.cursor + state_.count) % pageCount_;
}

bool VirtualShadowRedrawReference::Redraws(uint32 page, uint32 drawnFrame) const noexcept {
    const uint32 place =
        page >= state_.start ? page - state_.start : page + pageCount_ - state_.start;
    return place < state_.count && drawnFrame >= state_.first && drawnFrame <= state_.last;
}

} // namespace rocks::render
