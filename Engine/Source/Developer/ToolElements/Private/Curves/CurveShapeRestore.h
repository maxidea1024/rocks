#pragma once

#include <Core/Memory/Allocator.h>
#include <ToolElements/Curves/CurveSource.h>

namespace rocks::ui {

// 키의 보간·접선을 전에 읽은 값으로 돌린다(시간과 값은 그대로다). 접선 끌기를 취소하거나 여러
// 곡선을 고치다 실패했을 때 쓴다. 두 접선이 다른 사용자 접선도 그대로 돌아온다. 오류는
// CurveSource::EditKeys와 같다.
//
// 사용 예:
//   (void)RestoreCurveShapes(allocator, source, before);   // before는 고치기 전 ReadKeys의 키들
Result<void> RestoreCurveShapes(Allocator& allocator, CurveSource& source,
                                Span<const CurveKeyView> keys) noexcept;

} // namespace rocks::ui
