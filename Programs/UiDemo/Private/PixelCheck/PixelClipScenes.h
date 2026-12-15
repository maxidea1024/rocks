#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>

// 픽셀 비교의 clip·층 장면이다(Docs/Design/UiToolkit 49.4절 UO3b — UV6, 48장 clip 규칙). 장면마다
// 트리 짓기와 허용 영역(clip 누수 셈 마스크)이 짝이다. 장면 표는 PixelScenes.cpp에 있다.
namespace rocks::ui {

class PixelMask;

// clip 다섯 방식 장면의 너비다(칸 다섯 — 다른 장면은 128).
inline constexpr uint32 PixelClipModesWidth = 224;

// clip 다섯 방식(Inherit·ClipToBounds·ClipToBoundsWithoutIntersecting·ClipToBoundsAlways·
// OnDemand)을 보통 clip 칸 안에 한 칸씩 둔다. 칸의 자식은 칸 밖으로 넘친다. 224×96이다.
Result<SharedPtr<Element>> BuildPixelClipModes(Allocator& allocator) noexcept;
Result<void> MaskPixelClipModes(PixelMask& mask) noexcept;

// 15도 회전한 항상 clip 장벽 아래 보통 clip, 그 아래 교차 없는 clip이다. 교차 없는 clip은 보통
// clip을 벗어나지만 장벽은 넘지 못한다. 128×96이다.
Result<SharedPtr<Element>> BuildPixelRotatedBarrier(Allocator& allocator) noexcept;
Result<void> MaskPixelRotatedBarrier(PixelMask& mask) noexcept;

// 보통 clip 칸 안의 지연 그리기 둘: 내용 층 장식(DeferredBox)과 팝업 층 요소(트리에서 먼저 왔지만
// 팝업 층이 위)다. 둘 다 칸 clip을 벗어난다. 128×96이다.
Result<SharedPtr<Element>> BuildPixelDeferredLayers(Allocator& allocator) noexcept;
Result<void> MaskPixelDeferredLayers(PixelMask& mask) noexcept;

// OffscreenLayer 안의 교차 없는 clip이다(레이어는 장벽 — 48.2.3절). 표면이 있는 경로와 없는
// 경로(장면 표의 recordSurfaces)가 같은 트리·마스크를 쓴다. 128×96이다.
Result<SharedPtr<Element>> BuildPixelOffscreenLayer(Allocator& allocator) noexcept;
Result<void> MaskPixelOffscreenLayer(PixelMask& mask) noexcept;

} // namespace rocks::ui
