#pragma once

#include "CurveKeyList.h"

#include <Core/Math/Interval.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// 클립보드에 담는 곡선 키다(Docs/Design/UiToolkit 53.12.11절 규칙 1 — UE UCurveEditorCopyBuffer).
// 글자 형식은 JSON이라 다른 창과 다른 에디터로도 옮겨진다.
//
// 사용 예:
//   StringBuilder<> text(allocator);
//   (void)keys.Write(text);
//   CurveKeyClipboard read(allocator);
//   auto found = read.Read(text.View());   // 참이면 read.curves를 쓴다
struct CurveKeyClipboard {
    explicit CurveKeyClipboard(Allocator& allocator) noexcept : curves(allocator) {
    }

    // 오류: 할당 실패.
    Result<void> Write(StringBuilderBase& out) const noexcept;
    // text에 곡선 키가 없으면(다른 프로그램의 글 등) 거짓이고 비어 있다. 오류: 곡선 키이지만 읽을
    // 수 없으면 CorruptData, 할당 실패.
    Result<bool> Read(StringView text) noexcept;

    // 가장 이른 키와 가장 늦은 키의 시간이다. 키가 없으면 비어 있다.
    Optional<Interval<double>> TimeRange() const noexcept;

    // 붙일 때 키의 시간을 그대로 쓸지다(고른 키 없이 곡선 전체를 복사했을 때).
    bool absolute = false;
    // 키가 없는 곡선은 담지 않는다.
    Array<CurveKeyList> curves;
};

} // namespace rocks::ui
