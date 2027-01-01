#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rect.h>

namespace rocks::editor {

// 셸 self-test 픽셀 표본의 판정이다(Docs/Design/RocksStrata 16.14절). 캡처 RGBA(위에서 아래,
// 4 byte/픽셀, sRGB)만 보므로 장치 없이 시험한다.

// 캡처한 그림이다(rgba는 빌린다).
struct ShellImageView {
    Span<const uint8> rgba;
    uint32 width = 0;
    uint32 height = 0;

    Color At(uint32 x, uint32 y) const noexcept;
};

// 그림 픽셀 사각형이다(그림 안으로 자른 반열린 구간).
struct PixelRect {
    uint32 left = 0;
    uint32 top = 0;
    uint32 right = 0;
    uint32 bottom = 0;

    bool IsEmpty() const noexcept {
        return right <= left || bottom <= top;
    }
};

// 두 화소가 같은 색으로 보이는 채널 차이 상한(sRGB 8bit)이다(경계 필터·WARP 반올림).
inline constexpr int32 ShellPixelTolerance = 8;

// 창 좌표 경계를 그 경계로 그린 그림 픽셀 사각형으로 바꾼다. 그리기처럼 가까운 정수에
// 맞추고(.5는 올림) 그림 밖은 자른다.
PixelRect ToPixelRect(const Box2<float>& bounds, uint32 width, uint32 height) noexcept;

// 채널마다 ShellPixelTolerance 안이면 같은 색이다(알파는 보지 않는다).
bool SameShellColor(Color a, Color b) noexcept;

// 어느 색 채널이든 tolerance보다 크게 다른 픽셀 수다(알파는 보지 않는다). 크기가 다르면 right의
// 모든 픽셀이다.
uint32 CountChangedPixels(const ShellImageView& left, const ShellImageView& right,
                          int32 tolerance) noexcept;

// rect 가운데 화소가 background와 다른지다(그 영역을 그렸다). 빈 rect는 거짓이다.
bool IsPaintedOver(const ShellImageView& image, const PixelRect& rect, Color background) noexcept;

// rect 안쪽 모서리(left + 1, top + 1) 화소를 그 영역의 바탕으로 보고, 바탕과 다른 화소가 rect
// 안에 있는지다(글자·그림을 그렸다). 가로·세로가 3픽셀보다 작은 rect는 거짓이다.
bool HasMarksOnOwnBackground(const ShellImageView& image, const PixelRect& rect) noexcept;

// rect에 picture를 늘이거나 줄여 그렸는지다. 둘을 같은 수의 칸으로 나눠 칸마다 평균 색을 견준다
// (줄이기 필터가 달라도 평균은 거의 같다). 가장자리(둥근 모서리·테두리)는 보지 않는다. 한 칸이 두
// 화소보다 작으면 거짓이다.
bool ShowsScaledPicture(const ShellImageView& image, const PixelRect& rect,
                        const ShellImageView& picture) noexcept;

} // namespace rocks::editor
