#pragma once

#include <Core/Containers/Array.h>
#include <PlatformWindow/WindowIconImage.h>

namespace rocks::ui {

// 데모 창의 OS 아이콘(작업 표시줄·Alt+Tab)이다(Docs/Design/UiToolkit 19.6절). 엔진 아이콘 폴더의
// Rocks 로고(Common/RocksLogo.svg)를 크기마다 래스터화해 둔다.
//
// 사용 예:
//   DemoWindowIcons windowIcons(allocator);
//   if (windowIcons.Load()) { desc.icons = windowIcons.Images(); }
class DemoWindowIcons {
public:
    explicit DemoWindowIcons(Allocator& allocator) noexcept;

    // 로고를 읽어 크기마다 래스터화한다. 파일을 찾지 못하면 NotFound, 래스터화 실패는 그 오류다.
    Result<void> Load() noexcept;
    // 크기 순 그림들이다(Load 전·실패 뒤에는 비어 있다). 이 객체가 살아 있는 동안 유효하다.
    Span<const platform::WindowIconImage> Images() const noexcept;

private:
    // 래스터화하는 크기(화소)다 — 100–200% DPI의 작은·큰 아이콘과 Alt+Tab 큰 그림을 덮는다.
    static constexpr uint32 Sizes[] = {16, 24, 32, 48, 64, 256};
    static constexpr usize SizeCount = sizeof(Sizes) / sizeof(Sizes[0]);

    Allocator& allocator_;
    // 모든 크기의 화소를 이어 붙인 버퍼다(그림 span이 가리킨다).
    Array<uint8> pixels_;
    platform::WindowIconImage images_[SizeCount] = {};
    usize count_ = 0;
};

} // namespace rocks::ui
