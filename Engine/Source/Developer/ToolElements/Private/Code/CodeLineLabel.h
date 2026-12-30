#pragma once

#include "CodeLineText.h"

#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {

class AccessibleTextWriter;
class TextLabel;

// 셰이핑한 한 줄이다(CodeLineLabels가 만든다).
struct CodeLineLabel {
    explicit CodeLineLabel(Allocator& allocator) noexcept;
    ~CodeLineLabel() noexcept;

    // 글자가 그려지는 폭이다.
    float Width() const noexcept;
    // column 앞에 놓은 caret의 가로 자리다.
    float XOf(usize column) const noexcept;
    // 가로 자리 x에서 가장 가까운 글자 경계의 column이다.
    usize ColumnAt(float x) const noexcept;
    // 글자(클러스터) 하나 뒤·앞의 경계다. 더 없으면 줄의 끝·처음이다.
    usize NextColumn(usize column) const noexcept;
    usize PreviousColumn(usize column) const noexcept;
    // column이 글자 가운데면 그 글자 뒤다.
    usize SnapColumn(usize column) const noexcept;

    // 이 줄의 글자를 판독기용 글에 더한다. source는 셰이핑한 문서 줄(편 탭이 아닌 원래 글)이고
    // left는 줄의 왼쪽 끝이다.
    Result<void> WriteTo(Allocator& allocator, StringView source, float left,
                         AccessibleTextWriter& writer) const noexcept;

    usize line = 0;
    SharedPtr<TextLabel> label;
    CodeLineText text;
    // 칠할 때 쓴 줄 시작 state다.
    uint32 state = 0;
    // 줄 내용이 바뀌어 다시 셰이핑해야 한다.
    bool stale = true;
    bool recolor = true;
    // 이번 배치에서 쓴다.
    bool used = false;
};

} // namespace rocks::ui
