#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks::ui {

// RGBA 화소(위에서 아래, 4 byte/픽셀 — UiWindowSet::CaptureWindow·UiRenderer::TakeCapture의 꼴)를
// PPM(P6, RGB 8bit)으로 out에 쓴다(알파는 버린다). 화면 캡처를 사람이 보는 자료로 남길 때
// 쓴다(Docs/Design/RocksStrata 16.14절). 오류: rgba 크기가 width × height × 4가 아니거나 크기가
// 0이면 InvalidArgument, 할당 실패는 그 오류(out은 정하지 않는다).
//
// 사용 예:
//   Array<uint8> ppm(allocator);
//   if (auto encoded = EncodePpm(rgba.View(), width, height, ppm); encoded) { /* 파일로 쓴다 */ }
ROCKS_UIWINDOWHOST_API Result<void> EncodePpm(Span<const uint8> rgba, uint32 width, uint32 height,
                                              Array<uint8>& out) noexcept;

} // namespace rocks::ui
