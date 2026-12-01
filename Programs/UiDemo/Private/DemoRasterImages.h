#pragma once

#include <Core/Containers/Array.h>
#include <PlatformWindow/Window.h>
#include <PlatformWindow/WindowIconImage.h>

namespace rocks::ui {

// 엔진 아이콘 SVG 하나를 크기마다 래스터화한 그림 묶음이다(Docs/Design/UiToolkit 19.6절 창 아이콘,
// 25.2절 스포이드 커서). 크기 순 그림을 WindowDesc::icons·Window::SetCursorImages에 넘긴다.
//
// 사용 예:
//   DemoRasterImages windowIcons(allocator, WindowIconPath, WindowIconSizes);
//   if (windowIcons.Load()) { desc.icons = windowIcons.Images(); }
class DemoRasterImages {
public:
    // enginePath는 엔진 폴더 기준 SVG 경로, sizes는 정사각형 한 변(화소)들이다(둘 다 빌린다 —
    // 이 객체보다 오래 살아야 한다).
    DemoRasterImages(Allocator& allocator, StringView enginePath,
                     Span<const uint32> sizes) noexcept;

    // SVG를 읽어 크기마다 래스터화한다. 파일을 찾지 못하면 NotFound, 크기가 MaxImages보다 많으면
    // InvalidArgument, 래스터화 실패는 그 오류다.
    Result<void> Load() noexcept;
    // 크기 순 그림들이다(Load 전·실패 뒤에는 비어 있다). 이 객체가 살아 있는 동안 유효하다.
    Span<const platform::WindowIconImage> Images() const noexcept;

    // 한 묶음의 그림 수 상한이다.
    static constexpr usize MaxImages = 8;

private:
    Allocator& allocator_;
    StringView path_;
    Span<const uint32> sizes_;
    // 모든 크기의 화소를 이어 붙인 버퍼다(그림 span이 가리킨다).
    Array<uint8> pixels_;
    platform::WindowIconImage images_[MaxImages] = {};
    usize count_ = 0;
};

// 창 아이콘(Rocks 로고 — 19.6절)과 스포이드 커서(25.2절)의 경로·크기·hotspot이다.
inline constexpr StringView WindowIconPath = "Content/Ui/Icons/Common/RocksLogo.svg";
// 100–200% DPI의 작은·큰 아이콘과 Alt+Tab 큰 그림을 덮는다.
inline constexpr uint32 WindowIconSizes[] = {16, 24, 32, 48, 64, 256};
inline constexpr StringView EyeDropperCursorPath = "Content/Ui/Icons/ColorPicker/EyeDropper.svg";
// 100–300% DPI의 커서 크기(SM_CXCURSOR 32·48·64·96)다.
inline constexpr uint32 EyeDropperCursorSizes[] = {32, 48, 64, 96};
// 스포이드 끝(그림 왼쪽 아래)이다.
inline constexpr Vec2 EyeDropperCursorHotspot{0.12f, 0.98f};

// 창에 스포이드 커서 그림을 건다(25.2절). 그림이 없으면 아무것도 하지 않고, 실패는 원인을 로그로
// 남긴다(창은 Crosshair로 보인다).
void ApplyEyeDropperCursor(platform::Window& window,
                           Span<const platform::WindowIconImage> images) noexcept;

} // namespace rocks::ui
