#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>

// 픽셀 비교 장면의 화소 대조다(Docs/Design/UiToolkit 49.4절 UO3a). 화소는 RGBA8(위에서 아래
// 순서, 4 byte/픽셀)이다.
namespace rocks::ui {

// 기준과 대조할 때 채널 차이가 이 값을 넘는 화소가 "다른 화소"다. 장치마다 다르다(UO3c 측정 —
// Docs/Design/UiToolkit 49.4절):
// - 기준 장치 계열(소프트웨어 D3D11·D3D12 — WARP)은 기준과 비트까지 같아 0이다.
// - 다른 장치(Vulkan lavapipe, 하드웨어 OpenGL 등)는 혼합 반올림·글리프 표본 필터 차이로 색 차이가
//   lavapipe 최대 3, NVIDIA OpenGL 최대 4다. 알파 차이는 0이다. 새 장치가 넘으면 재서 이 값과 절을
//   함께 고친다.
inline constexpr uint8 PixelReferenceDeviceTolerance = 0;
inline constexpr uint8 PixelOtherDeviceTolerance = 4;
// clip 누수 셈에서 바탕색과 비교하는 채널 허용치다(대조 허용치와 따로 — 모든 장치에서 바탕은 정확히
// 지운 색이다).
inline constexpr uint8 PixelLeakTolerance = 0;
// 다른 화소가 전체의 이 비율을 넘으면 실패다(0이면 다른 화소가 하나라도 있으면 실패 — 화소마다
// 허용치 안이어야 한다. 부분적인 큰 차이를 비율로 묻지 않는다).
inline constexpr double PixelDifferentRatioLimit = 0.0;
// RGBA8 화소 하나의 byte 수다.
inline constexpr usize PixelRgbaBytes = 4;

struct PixelDifference {
    // 다른 화소 수다.
    uint64 differentPixels = 0;
    // 모든 화소에서 가장 큰 색(RGB) 채널 차이와 알파 차이다(tolerance 이하 화소 포함 — 반투명
    // 겹침의 혼합 차이를 색과 알파로 나눠 본다, 49.4절 UO3c 측정).
    uint8 maxColorDifference = 0;
    uint8 maxAlphaDifference = 0;
    // 처음(행 우선) 다른 화소다(differentPixels가 0이면 뜻이 없다).
    uint32 firstX = 0;
    uint32 firstY = 0;
};

// actual과 expected(둘 다 width × height RGBA8)를 tolerance로 대조한다. 크기가 맞지 않으면
// InvalidArgument다.
Result<PixelDifference> ComparePixels(Span<const uint8> actual, Span<const uint8> expected,
                                      uint32 width, uint32 height, uint8 tolerance) noexcept;

// 다른 화소 수가 width × height × PixelDifferentRatioLimit 이하이면 true다.
bool WithinPixelLimits(const PixelDifference& difference, uint32 width, uint32 height) noexcept;

// 차이 그림을 out(RGBA8)에 만든다: 다른 화소는 빨강, 같은 화소는 actual을 1/4 밝기 회색으로.
// 크기가 맞지 않으면 InvalidArgument, 할당 실패는 OutOfMemory다.
Result<void> MakePixelDifferenceImage(Span<const uint8> actual, Span<const uint8> expected,
                                      uint32 width, uint32 height, uint8 tolerance,
                                      Array<uint8>& out) noexcept;

// 표시 그림을 out(RGBA8)에 만든다: marks(화소마다 1 byte)가 0이 아닌 화소는 빨강, 나머지는 actual을
// 1/4 밝기 회색으로(clip 누수 그림 — PixelMask::CountLeaks). actual이 marks 화소 수 × 4 byte가
// 아니면 InvalidArgument, 할당 실패는 OutOfMemory다.
Result<void> MakePixelMarkImage(Span<const uint8> actual, Span<const uint8> marks,
                                Array<uint8>& out) noexcept;

} // namespace rocks::ui
