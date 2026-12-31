#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Input/InputTypes.h>

namespace rocks::web {

// 문서를 읽는 상태다(UE EWebBrowserDocumentState).
enum class DocumentState : uint8 {
    // 아직 아무 문서도 요청하지 않았다.
    NoDocument,
    Loading,
    Completed,
    // 주 프레임을 읽지 못했거나 페이지 프로세스가 죽었다. 다시 읽으면 Loading이 된다.
    Failed
};

// 페이지 크기다. size는 CSS 화소, scale은 CSS 화소 하나의 장치 화소 수다. 한 화면의 장치 화소는
// PixelWidth·PixelHeight다.
struct BrowserViewport {
    uint32 width = 1;
    uint32 height = 1;
    float scale = 1.0f;

    bool operator==(const BrowserViewport&) const noexcept = default;
};

// 받아들이는 한 변의 상한(CSS 화소)과 배율 범위다. 넘는 값은 InvalidArgument다.
inline constexpr uint32 MaxBrowserSide = 8192;
inline constexpr float MinBrowserScale = 0.25f;
inline constexpr float MaxBrowserScale = 8.0f;

constexpr bool IsValidViewport(const BrowserViewport& viewport) noexcept {
    return viewport.width != 0 && viewport.height != 0 && viewport.width <= MaxBrowserSide &&
           viewport.height <= MaxBrowserSide && viewport.scale >= MinBrowserScale &&
           viewport.scale <= MaxBrowserScale;
}

// 엔진이 그린 화면 한 장이다. pixels는 위에서 아래 순서의 BGRA8(알파를 미리 곱함, sRGB 부호화,
// 줄 사이 빈칸 없음)이며 알림이 돌아올 때까지만 유효하다.
struct BrowserFrame {
    uint32 width = 0;
    uint32 height = 0;
    Span<const uint8> pixels;
};

inline constexpr uint32 BrowserFrameBytesPerPixel = 4;

// 입력과 함께 눌려 있던 보조 키다.
struct BrowserModifiers {
    bool shift = false;
    bool control = false;
    bool alt = false;
    bool super = false;
};

enum class BrowserPointerAction : uint8 {
    Move,
    Down,
    Up,
    // 포인터가 페이지 밖으로 나갔다.
    Leave
};

// 마우스 입력이다. 위치는 페이지 왼쪽 위 기준 CSS 화소다.
struct BrowserPointer {
    BrowserPointerAction action = BrowserPointerAction::Move;
    Vec2 position{};
    input::MouseButton button = input::MouseButton::Left;
    uint8 clickCount = 1;
    // 이 입력 뒤 눌려 있는 버튼이다(MouseButton 순서의 비트 집합 — 끌기 판정).
    uint8 heldButtons = 0;
    BrowserModifiers modifiers{};
};

enum class BrowserTouchPhase : uint8 {
    Began,
    Moved,
    Ended,
    Cancelled
};

struct BrowserTouch {
    BrowserTouchPhase phase = BrowserTouchPhase::Began;
    uint32 id = 0;
    Vec2 position{};
    BrowserModifiers modifiers{};
};

struct BrowserKey {
    input::Key key = input::Key::None;
    bool down = true;
    bool repeat = false;
    BrowserModifiers modifiers{};
};

} // namespace rocks::web
