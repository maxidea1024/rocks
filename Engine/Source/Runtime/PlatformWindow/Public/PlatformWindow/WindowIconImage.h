#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

namespace rocks::platform {

// OS 창 아이콘 그림 하나다(Docs/Design/UiToolkit 19.6절 — 작업 표시줄·Alt+Tab·OS 제목 막대).
// 화소는 straight alpha RGBA, 첫 줄이 위다. 창 생성 동안만 빌린다(창이 OS 아이콘으로 복사한다).
//
// 사용 예:
//   const WindowIconImage icons[] = {{16, 16, small.View()}, {32, 32, large.View()}};
//   desc.icons = icons;
struct WindowIconImage {
    uint32 width = 0;
    uint32 height = 0;
    Span<const uint8> rgba{};

    // 크기가 0이 아니고 화소 수가 너비 × 높이 × 4인지다.
    bool IsValid() const noexcept {
        return width != 0 && height != 0 &&
               rgba.Size() == static_cast<usize>(width) * static_cast<usize>(height) * 4;
    }
};

// 그림이 모두 바른지다(Window::Create가 창을 만들기 전에 거른다).
inline bool AreWindowIconsValid(Span<const WindowIconImage> icons) noexcept {
    for (const WindowIconImage& icon : icons) {
        if (!icon.IsValid()) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::platform
