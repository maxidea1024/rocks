#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::ui {

// line을 고정폭 글꼴로 놓았을 때의 칸 수다. 탭은 다음 탭 자리까지, 한중일 글자와 이모지는 두 칸,
// 결합 문자는 0칸이다. 가로 스크롤 범위를 셰이핑하지 않고 어림할 때 쓴다.
usize CountCodeCells(StringView line, uint32 tabWidth) noexcept;

// 화면에 셰이핑할 한 줄이다(Docs/Design/UiToolkit 53.13.4절). 탭은 공백으로 펴고 그릴 수 없는 제어
// 문자는 대체 글자로 바꾼다. 문서의 column과 보이는 글자의 byte 자리를 서로 바꿔 준다.
//
// 사용 예:
//   CodeLineText text(allocator);
//   (void)text.Assign("\tint a;", 4);        // Shown() == "    int a;"
//   text.ToShown(1);                          // 4
//   text.ToColumn(3);                         // 1 (탭의 가까운 쪽 끝)
class CodeLineText {
public:
    explicit CodeLineText(Allocator& allocator) noexcept;

    // 실패하면 빈 줄이 된다.
    Result<void> Assign(StringView line, uint32 tabWidth) noexcept;
    StringView Shown() const noexcept;
    // 문서 줄의 byte 수다.
    usize ColumnCount() const noexcept;
    usize ToShown(usize column) const noexcept;
    // 바꾼 글자 가운데면 가까운 쪽 끝이다.
    usize ToColumn(usize shown) const noexcept;

private:
    // 길이가 달라진 글자다. 문서에서는 늘 1 byte다.
    struct Swap {
        usize column = 0;
        usize shown = 0;
        usize shownBytes = 0;
    };

    String shown_;
    Array<Swap> swaps_;
    usize columns_ = 0;
};

} // namespace rocks::ui
